# c-hcl grammar (declarative HCL subset)

This document specifies **exactly what c-hcl parses** — the declarative subset
of HCL native syntax: bodies of attributes and (optionally labeled) blocks whose
values are scalars or lists. It is derived directly from the hand-written lexer
(`next()`) and recursive-descent parser (`parse_body` / `parse_value_cur`) in
`hcl.c`; when they change, change this too.

c-hcl is deliberately **not** an expression language. There is no interpolation
(`${...}`), no operators, no functions, no heredocs, and no object-value
literals. If you need those, use the sibling project
[libhcl/c-hcl2](https://github.com/libhcl/c-hcl2), which implements the HCL2
expression engine. Because c-hcl has no expressions, this document has **no
operator-precedence table** — the entire grammar is the small EBNF in §2.

---

## 1. Lexical grammar

The lexer (`next()`) is a single-character-lookahead scanner. It tracks line
numbers for error messages and skips, between tokens:

- ASCII whitespace,
- `#` line comments (to end of line),
- `//` line comments (to end of line),
- `/* ... */` block comments (not nested — the first `*/` closes).

```
STRING = '"' { strchar | escape } '"' ;
         escape = "\n" | "\t" | "\r" | "\\\"" | "\\\\" ;
         (* any other "\x" yields the literal character x; a newline inside a
            string is allowed and bumps the line counter; the inner buffer is
            bounded at 1024 bytes, beyond which the token is T_ERR *)

NUMBER = [ "-" ] { DIGIT | "." } ;
         (* must contain at least one DIGIT, otherwise T_ERR; parsed with
            strtod(), so "12", "-3", "0.5", "-2.75" are accepted. There is no
            exponent form — that is a c-hcl2 feature *)

IDENT  = ID_START { ID_CHAR } ;
ID_START = ALPHA | "_" ;
ID_CHAR  = ALNUM | "_" | "-" ;
         (* the keywords true / false / null are lexed as IDENT and
            recognised in the parser, not by the lexer *)
```

Punctuation tokens: `{` `T_LBRACE`, `}` `T_RBRACE`, `[` `T_LBRACK`,
`]` `T_RBRACK`, `=` `T_EQ`, `,` `T_COMMA`. Any other byte that starts none of
the above is `T_ERR`.

---

## 2. Syntactic grammar (EBNF)

`{ X }` = zero or more, `[ X ]` = optional. The entry point is `hcl_parse`,
which parses a top-level `body` and then requires end-of-input.

```ebnf
document  = body EOF ;

body      = { attribute | block } ;
            (* a body is a sequence of attributes and blocks in any order;
               at the top level it ends at EOF, inside a block at "}" *)

attribute = IDENT "=" value ;

block     = IDENT { label } "{" body "}" ;
label     = STRING | IDENT ;
            (* zero or more labels between the block type and its body, e.g.
               service "api" "primary" { ... } *)

value     = STRING
          | NUMBER
          | "true" | "false" | "null"
          | list ;

list      = "[" [ value { "," value } [ "," ] ] "]" ;
            (* comma-separated; trailing comma allowed; may be empty;
               elements are themselves values, so lists may nest *)
```

### Notes on the productions

- **Attribute vs. block** — disambiguated by one token of lookahead after the
  name: if the next token is `=` it is an attribute, otherwise a block (the name
  becomes the block *type*, followed by any labels and a `{ ... }` body).
- **Keywords** — `true`, `false`, `null` are matched by string compare in the
  value parser; any *other* bare identifier in value position is an error
  ("unexpected identifier in value"). In particular, an identifier is **not** a
  valid scalar value — values are only scalars or lists.
- **Lists are the only composite value** — there are no object/map values
  (`{ ... }` only ever introduces a *block* body, never a value). List elements
  may themselves be lists, so `[[1, 2], [3]]` is valid.
- **No expressions** — `=` binds a single literal value; there is no arithmetic,
  comparison, conditional, or interpolation. A `"${x}"` string is just a literal
  string containing those bytes.

### Example

```hcl
name     = "demo"          # attribute, string value
replicas = 3               # attribute, number value
tags     = ["web", "edge"] # attribute, list value

service "api" "primary" {  # block: type "service", labels "api"/"primary"
  port = 8080
  upstream { host = "10.0.0.1" }   # nested block, no labels
}
```

---

## 3. AST node kinds

`hcl_parse` builds an immutable tree (structs in `hcl_internal.h`), walked via
the public accessors in `hcl.h`:

| Type        | Holds                                              | Accessors |
|-------------|----------------------------------------------------|-----------|
| `hcl_doc`   | the root `hcl_body`                                | `hcl_doc_root` |
| `hcl_body`  | arrays of `hcl_attr*` and `hcl_block*`             | `hcl_body_attr`, `hcl_body_block_count`, `hcl_body_block_at` |
| `hcl_attr`  | `name` + `hcl_value*`                              | (reached via `hcl_body_attr`) |
| `hcl_block` | `type`, `labels[]`, child `hcl_body`              | `hcl_block_type`, `hcl_block_label_count`, `hcl_block_label`, `hcl_block_body` |
| `hcl_value` | one of `HCL_STRING`/`HCL_NUMBER`/`HCL_BOOL`/`HCL_NULL`/`HCL_LIST` | `hcl_value_kind`, `hcl_value_string`, `hcl_value_number`, `hcl_value_bool`, `hcl_value_list_count`, `hcl_value_list_at` |

---

## 4. Parsing strategy (why hand-written)

Both the lexer and the parser are hand-written C — **no flex/bison/ragel**, no
build-time code generation. The grammar above is small and regular, so:

- **Recursive descent** maps one-to-one onto the EBNF: `parse_body` handles the
  `body` production and calls `parse_value_cur` for `value`/`list`. No
  precedence machinery is needed because there are no operators.
- **Zero dependencies / build-from-source** — `cc hcl.c ast.c` is the whole
  build; consumers vendoring this as a submodule need no extra tooling.
- **100 %-instrumentable** — every line is reachable by tests (including
  out-of-memory paths via the `HCL_FAULT_INJECT` allocation-budget hook), which
  table-driven generated parsers make impractical.
- **Precise errors** — `seterr` reports a message plus the line number from the
  lexer's counter.

The richer sibling [c-hcl2](https://github.com/libhcl/c-hcl2) is also
hand-written, but its expression layer uses a Pratt (precedence-climbing) parser
— see its [GRAMMAR.md](https://github.com/libhcl/c-hcl2/blob/master/GRAMMAR.md).
