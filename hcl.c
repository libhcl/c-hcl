#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "hcl.h"
#include "hcl_alloc.h"
#include "hcl_internal.h"

#ifdef HCL_FAULT_INJECT
int hcl_alloc_budget = -1; /* storage; wrappers + macros live in hcl_alloc.h */
#endif

static bool push(void ***arr, size_t *n, void *item) {
  void **na = realloc(*arr, (*n + 1) * sizeof(void *));
  if (na == NULL)
    return false;
  *arr = na;
  na[*n] = item;
  (*n)++;
  return true;
}

/* ===========================================================================
 * Lexer + parser
 * ===========================================================================*/
enum tok {
  T_EOF,
  T_ERR,
  T_IDENT,
  T_STRING,
  T_NUMBER,
  T_LBRACE,
  T_RBRACE,
  T_LBRACK,
  T_RBRACK,
  T_EQ,
  T_COMMA,
};

struct parser {
  const char *p, *end;
  int line;
  enum tok tok;
  char text[1024];
  bool oom;
  char *err;
  size_t errsz;
};

static void seterr(struct parser *p, const char *msg) {
  if (p->err != NULL && p->errsz > 0 && p->err[0] == '\0')
    snprintf(p->err, p->errsz, "hcl: %s at line %d", msg, p->line);
}

static bool ident_start(int c) { return isalpha(c) || c == '_'; }
static bool ident_char(int c) { return isalnum(c) || c == '_' || c == '-'; }

static void next(struct parser *p) {
  for (;;) {
    while (p->p < p->end && isspace((unsigned char)*p->p)) {
      if (*p->p == '\n')
        p->line++;
      p->p++;
    }
    if (p->p < p->end && *p->p == '#') {
      while (p->p < p->end && *p->p != '\n')
        p->p++;
      continue;
    }
    if (p->end - p->p >= 2 && p->p[0] == '/' && p->p[1] == '/') {
      while (p->p < p->end && *p->p != '\n')
        p->p++;
      continue;
    }
    if (p->end - p->p >= 2 && p->p[0] == '/' && p->p[1] == '*') {
      p->p += 2;
      while (p->end - p->p >= 2 && !(p->p[0] == '*' && p->p[1] == '/')) {
        if (*p->p == '\n')
          p->line++;
        p->p++;
      }
      if (p->end - p->p >= 2)
        p->p += 2;
      continue;
    }
    break;
  }
  if (p->p >= p->end) {
    p->tok = T_EOF;
    return;
  }
  char c = *p->p;
  switch (c) {
  case '{':
    p->p++;
    p->tok = T_LBRACE;
    return;
  case '}':
    p->p++;
    p->tok = T_RBRACE;
    return;
  case '[':
    p->p++;
    p->tok = T_LBRACK;
    return;
  case ']':
    p->p++;
    p->tok = T_RBRACK;
    return;
  case '=':
    p->p++;
    p->tok = T_EQ;
    return;
  case ',':
    p->p++;
    p->tok = T_COMMA;
    return;
  }
  if (c == '"') {
    p->p++;
    size_t n = 0;
    while (p->p < p->end && *p->p != '"') {
      char ch = *p->p++;
      if (ch == '\\' && p->p < p->end) {
        char e = *p->p++;
        switch (e) {
        case 'n':
          ch = '\n';
          break;
        case 't':
          ch = '\t';
          break;
        case 'r':
          ch = '\r';
          break;
        case '"':
          ch = '"';
          break;
        case '\\':
          ch = '\\';
          break;
        default:
          ch = e;
          break;
        }
      } else if (ch == '\n') {
        p->line++;
      }
      if (n + 1 >= sizeof(p->text)) {
        p->tok = T_ERR;
        return;
      }
      p->text[n++] = ch;
    }
    if (p->p >= p->end) {
      p->tok = T_ERR; /* unterminated string */
      return;
    }
    p->p++; /* closing quote */
    p->text[n] = '\0';
    p->tok = T_STRING;
    return;
  }
  if (c == '-' || isdigit((unsigned char)c)) {
    size_t n = 0;
    if (c == '-') {
      p->text[n++] = *p->p++;
    }
    size_t digits = 0;
    while (p->p < p->end && (isdigit((unsigned char)*p->p) || *p->p == '.')) {
      if (isdigit((unsigned char)*p->p))
        digits++;
      if (n + 1 >= sizeof(p->text)) {
        p->tok = T_ERR;
        return;
      }
      p->text[n++] = *p->p++;
    }
    if (digits == 0) {
      p->tok = T_ERR;
      return;
    }
    p->text[n] = '\0';
    p->tok = T_NUMBER;
    return;
  }
  if (ident_start((unsigned char)c)) {
    size_t n = 0;
    while (p->p < p->end && ident_char((unsigned char)*p->p)) {
      if (n + 1 >= sizeof(p->text)) {
        p->tok = T_ERR;
        return;
      }
      p->text[n++] = *p->p++;
    }
    p->text[n] = '\0';
    p->tok = T_IDENT;
    return;
  }
  p->tok = T_ERR;
}

/* Parse a value whose first token is already in p->tok. */
static hcl_value *parse_value_cur(struct parser *p) {
  if (p->tok == T_STRING) {
    hcl_value *v = calloc(1, sizeof(*v));
    if (v == NULL) {
      p->oom = true;
      return NULL;
    }
    v->kind = HCL_STRING;
    v->str = strdup(p->text);
    if (v->str == NULL) {
      p->oom = true;
      free(v);
      return NULL;
    }
    return v;
  }
  if (p->tok == T_NUMBER) {
    hcl_value *v = calloc(1, sizeof(*v));
    if (v == NULL) {
      p->oom = true;
      return NULL;
    }
    v->kind = HCL_NUMBER;
    v->num = strtod(p->text, NULL);
    return v;
  }
  if (p->tok == T_IDENT) {
    hcl_value *v = calloc(1, sizeof(*v));
    if (v == NULL) {
      p->oom = true;
      return NULL;
    }
    if (strcmp(p->text, "true") == 0) {
      v->kind = HCL_BOOL;
      v->boolean = true;
    } else if (strcmp(p->text, "false") == 0) {
      v->kind = HCL_BOOL;
      v->boolean = false;
    } else if (strcmp(p->text, "null") == 0) {
      v->kind = HCL_NULL;
    } else {
      seterr(p, "unexpected identifier in value (only true/false/null allowed)");
      free(v);
      return NULL;
    }
    return v;
  }
  if (p->tok == T_LBRACK) {
    hcl_value *v = calloc(1, sizeof(*v));
    if (v == NULL) {
      p->oom = true;
      return NULL;
    }
    v->kind = HCL_LIST;
    next(p);
    if (p->tok == T_RBRACK)
      return v; /* empty list */
    for (;;) {
      hcl_value *e = parse_value_cur(p);
      if (e == NULL) {
        value_free(v);
        return NULL;
      }
      if (!push((void ***)&v->items, &v->n, e)) {
        p->oom = true;
        value_free(e);
        value_free(v);
        return NULL;
      }
      next(p);
      if (p->tok == T_COMMA) {
        next(p);
        if (p->tok == T_RBRACK)
          return v; /* trailing comma */
        continue;
      }
      if (p->tok == T_RBRACK)
        return v;
      seterr(p, "expected ',' or ']' in list");
      value_free(v);
      return NULL;
    }
  }
  seterr(p, p->tok == T_ERR ? "invalid token in value" : "expected a value");
  return NULL;
}

/* Parse a body until '}' (block) or EOF (top level). The terminator is
 * consumed; the caller checks p->tok to know which it was. */
static hcl_body *parse_body(struct parser *p) {
  hcl_body *b = calloc(1, sizeof(*b));
  if (b == NULL) {
    p->oom = true;
    return NULL;
  }
  for (;;) {
    next(p);
    if (p->tok == T_RBRACE || p->tok == T_EOF)
      return b;
    if (p->tok != T_IDENT) {
      seterr(p, p->tok == T_ERR ? "invalid token" : "expected an attribute or block name");
      body_free(b);
      return NULL;
    }
    char name[sizeof(p->text)];
    snprintf(name, sizeof(name), "%s", p->text);
    next(p);
    if (p->tok == T_EQ) {
      next(p);
      hcl_value *v = parse_value_cur(p);
      if (v == NULL) {
        body_free(b);
        return NULL;
      }
      hcl_attr *a = calloc(1, sizeof(*a));
      if (a == NULL) {
        p->oom = true;
        value_free(v);
        body_free(b);
        return NULL;
      }
      a->value = v;
      a->name = strdup(name);
      if (a->name == NULL || !push((void ***)&b->attrs, &b->nattr, a)) {
        p->oom = true;
        attr_free(a);
        body_free(b);
        return NULL;
      }
    } else {
      hcl_block *bl = calloc(1, sizeof(*bl));
      if (bl == NULL) {
        p->oom = true;
        body_free(b);
        return NULL;
      }
      bl->type = strdup(name);
      if (bl->type == NULL) {
        p->oom = true;
        block_free(bl);
        body_free(b);
        return NULL;
      }
      while (p->tok == T_STRING || p->tok == T_IDENT) {
        char *lab = strdup(p->text);
        if (lab == NULL || !push((void ***)&bl->labels, &bl->nlabel, lab)) {
          p->oom = true;
          free(lab);
          block_free(bl);
          body_free(b);
          return NULL;
        }
        next(p);
      }
      if (p->tok != T_LBRACE) {
        seterr(p, "expected '{' to begin a block body");
        block_free(bl);
        body_free(b);
        return NULL;
      }
      bl->body = parse_body(p);
      if (bl->body == NULL) {
        block_free(bl);
        body_free(b);
        return NULL;
      }
      if (p->tok != T_RBRACE) {
        seterr(p, "unterminated block (expected '}')");
        block_free(bl);
        body_free(b);
        return NULL;
      }
      if (!push((void ***)&b->blocks, &b->nblock, bl)) {
        p->oom = true;
        block_free(bl);
        body_free(b);
        return NULL;
      }
    }
  }
}

hcl_doc *hcl_parse(const char *src, size_t len, char *err, size_t errsz) {
  struct parser p = {.p = src, .end = src + len, .line = 1, .err = err, .errsz = errsz};
  if (err != NULL && errsz > 0)
    err[0] = '\0';
  hcl_body *root = parse_body(&p);
  if (root == NULL) {
    if (p.oom)
      seterr(&p, "out of memory");
    return NULL;
  }
  if (p.tok != T_EOF) {
    seterr(&p, "unexpected '}'");
    body_free(root);
    return NULL;
  }
  hcl_doc *doc = calloc(1, sizeof(*doc));
  if (doc == NULL) {
    body_free(root);
    seterr(&p, "out of memory");
    return NULL;
  }
  doc->root = root;
  return doc;
}
