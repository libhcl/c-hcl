<p align="center"><img src="https://raw.githubusercontent.com/libhcl/brand/main/social/libhcl.png" alt="libhcl/c-hcl" width="720"></p>

# c-hcl

A small, dependency-free C parser for the **declarative subset of HCL native
syntax** — bodies of attributes and (optionally labeled) blocks, whose values
are strings, numbers, booleans, `null`, or lists thereof.

It is meant for **configuration**, not computation: there is no support for HCL
expressions, interpolation (`${...}`), functions, heredocs, or object-value
literals. That keeps it tiny (one `.c`/`.h`, no third-party code) and easy to
embed in any C project.

The exact grammar that is parsed — lexical tokens, the EBNF, and the parsing
strategy — is documented in [GRAMMAR.md](GRAMMAR.md).

```hcl
# example.hcl
name    = "demo"
replicas = 3
tags     = ["web", "edge"]

service "api" "primary" {
  port = 8080
  upstream { host = "10.0.0.1" }
}
```

## Usage

```c
#include "hcl.h"

char err[256];
hcl_doc *doc = hcl_parse(src, len, err, sizeof err);
if (!doc) { fprintf(stderr, "%s\n", err); return 1; }

const hcl_body *root = hcl_doc_root(doc);

const hcl_value *name = hcl_body_attr(root, "name");
puts(hcl_value_string(name));                 // "demo"

double n;
hcl_value_number(hcl_body_attr(root, "replicas"), &n);   // 3

const hcl_value *tags = hcl_body_attr(root, "tags");
for (size_t i = 0; i < hcl_value_list_count(tags); i++)
  puts(hcl_value_string(hcl_value_list_at(tags, i)));

for (size_t i = 0; i < hcl_body_block_count(root, "service"); i++) {
  const hcl_block *s = hcl_body_block_at(root, "service", i);
  const char *label = hcl_block_label(s, 0);                // "api"
  const hcl_value *port = hcl_body_attr(hcl_block_body(s), "port");
  // ...
}

hcl_free(doc);
```

See [`hcl.h`](hcl.h) for the full API and [`examples/demo.c`](examples/demo.c).

## Grammar

```
body   := ( attr | block )*
attr   := IDENT '=' value
block  := IDENT label* '{' body '}'
label  := STRING | IDENT
value  := STRING | NUMBER | 'true' | 'false' | 'null'
        | '[' ( value ( ',' value )* ','? )? ']'
```

Comments are `#`, `//` (to end of line) and `/* ... */`.

## Build & test

```sh
make            # builds libhcl.a
make test       # unit tests (add SANITIZE=address on a system clang)
make cover      # llvm-cov report
make example    # builds examples/demo
make install    # installs libhcl.a + hcl.h under $(PREFIX) (default /usr/local)
```

No toolchain installed? With [pkgx](https://pkgx.sh):

```sh
dev             # if pkgx `dev` is integrated (reads pkgx.yaml)
./taskw test    # otherwise: uses task if present, else pkgx provides everything
```

The test suite (`make test`) runs under AddressSanitizer and includes allocation
fault-injection; measured coverage is 100% of functions and ~99% of lines (the
remainder being defensive NULL guards).

## License

BSD-3-Clause. See [LICENSE](LICENSE).
