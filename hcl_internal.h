#ifndef C_HCL_INTERNAL_H
#define C_HCL_INTERNAL_H

/* Private declarations shared between hcl.c (lexer + parser) and ast.c
 * (free + accessors). Not part of the public API. */
#include "hcl.h"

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

/* AST destructors (defined in ast.c, used by the parser's error paths). */
void value_free(hcl_value *v);
void attr_free(hcl_attr *a);
void block_free(hcl_block *b);
void body_free(hcl_body *b);

#endif /* C_HCL_INTERNAL_H */
