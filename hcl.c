#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "hcl.h"

#ifdef HCL_FAULT_INJECT
/* Test-only allocation fault injection: the (budget+1)-th allocation fails once
 * (one-shot), so the unit test can sweep every out-of-memory branch. Defined
 * before the malloc-family macros so these wrappers call libc. */
int hcl_alloc_budget = -1;
static bool hcl_should_fail(void) {
  if (hcl_alloc_budget < 0)
    return false;
  if (hcl_alloc_budget == 0) {
    hcl_alloc_budget = -1;
    return true;
  }
  hcl_alloc_budget--;
  return false;
}
static void *hcl_calloc(size_t a, size_t b) { return hcl_should_fail() ? NULL : calloc(a, b); }
static void *hcl_realloc(void *p, size_t n) { return hcl_should_fail() ? NULL : realloc(p, n); }
static char *hcl_strdup(const char *s) { return hcl_should_fail() ? NULL : strdup(s); }
#define calloc hcl_calloc
#define realloc hcl_realloc
#define strdup hcl_strdup
#endif

/* ===========================================================================
 * AST
 * ===========================================================================*/
struct hcl_value {
  hcl_kind kind;
  char *str;         /* HCL_STRING */
  double num;        /* HCL_NUMBER */
  bool boolean;      /* HCL_BOOL */
  hcl_value **items; /* HCL_LIST */
  size_t n;
};
struct hcl_attr {
  char *name;
  hcl_value *value;
};
struct hcl_block {
  char *type;
  char **labels;
  size_t nlabel;
  hcl_body *body;
};
struct hcl_body {
  hcl_attr **attrs;
  size_t nattr;
  hcl_block **blocks;
  size_t nblock;
};
struct hcl_doc {
  hcl_body *root;
};

static void value_free(hcl_value *v) {
  if (v == NULL)
    return;
  free(v->str);
  for (size_t i = 0; i < v->n; i++)
    value_free(v->items[i]);
  free(v->items);
  free(v);
}
static void body_free(hcl_body *b);
static void attr_free(hcl_attr *a) {
  if (a == NULL)
    return;
  free(a->name);
  value_free(a->value);
  free(a);
}
static void block_free(hcl_block *b) {
  if (b == NULL)
    return;
  free(b->type);
  for (size_t i = 0; i < b->nlabel; i++)
    free(b->labels[i]);
  free(b->labels);
  body_free(b->body);
  free(b);
}
static void body_free(hcl_body *b) {
  if (b == NULL)
    return;
  for (size_t i = 0; i < b->nattr; i++)
    attr_free(b->attrs[i]);
  free(b->attrs);
  for (size_t i = 0; i < b->nblock; i++)
    block_free(b->blocks[i]);
  free(b->blocks);
  free(b);
}

void hcl_free(hcl_doc *doc) {
  if (doc == NULL)
    return;
  body_free(doc->root);
  free(doc);
}

/* Append `item` to a dynamic pointer array. Returns false on OOM. */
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

/* ===========================================================================
 * Accessors
 * ===========================================================================*/
const hcl_body *hcl_doc_root(const hcl_doc *doc) { return doc ? doc->root : NULL; }

const hcl_value *hcl_body_attr(const hcl_body *body, const char *name) {
  if (body == NULL)
    return NULL;
  for (size_t i = 0; i < body->nattr; i++) {
    if (strcmp(body->attrs[i]->name, name) == 0)
      return body->attrs[i]->value;
  }
  return NULL;
}

size_t hcl_body_block_count(const hcl_body *body, const char *type) {
  if (body == NULL)
    return 0;
  size_t n = 0;
  for (size_t i = 0; i < body->nblock; i++) {
    if (type == NULL || strcmp(body->blocks[i]->type, type) == 0)
      n++;
  }
  return n;
}

const hcl_block *hcl_body_block_at(const hcl_body *body, const char *type, size_t idx) {
  if (body == NULL)
    return NULL;
  size_t n = 0;
  for (size_t i = 0; i < body->nblock; i++) {
    if (type == NULL || strcmp(body->blocks[i]->type, type) == 0) {
      if (n == idx)
        return body->blocks[i];
      n++;
    }
  }
  return NULL;
}

const char *hcl_block_type(const hcl_block *b) { return b ? b->type : NULL; }
size_t hcl_block_label_count(const hcl_block *b) { return b ? b->nlabel : 0; }
const char *hcl_block_label(const hcl_block *b, size_t i) {
  return (b != NULL && i < b->nlabel) ? b->labels[i] : NULL;
}
const hcl_body *hcl_block_body(const hcl_block *b) { return b ? b->body : NULL; }

hcl_kind hcl_value_kind(const hcl_value *v) { return v->kind; }
const char *hcl_value_string(const hcl_value *v) {
  return (v != NULL && v->kind == HCL_STRING) ? v->str : NULL;
}
bool hcl_value_number(const hcl_value *v, double *out) {
  if (v == NULL || v->kind != HCL_NUMBER)
    return false;
  if (out != NULL)
    *out = v->num;
  return true;
}
bool hcl_value_bool(const hcl_value *v, bool *out) {
  if (v == NULL || v->kind != HCL_BOOL)
    return false;
  if (out != NULL)
    *out = v->boolean;
  return true;
}
size_t hcl_value_list_count(const hcl_value *v) {
  return (v != NULL && v->kind == HCL_LIST) ? v->n : 0;
}
const hcl_value *hcl_value_list_at(const hcl_value *v, size_t i) {
  return (v != NULL && v->kind == HCL_LIST && i < v->n) ? v->items[i] : NULL;
}
