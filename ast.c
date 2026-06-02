#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "hcl.h"
#include "hcl_internal.h"

void value_free(hcl_value *v) {
  if (v == NULL)
    return;
  free(v->str);
  for (size_t i = 0; i < v->n; i++)
    value_free(v->items[i]);
  free(v->items);
  free(v);
}
void attr_free(hcl_attr *a) {
  if (a == NULL)
    return;
  free(a->name);
  value_free(a->value);
  free(a);
}
void block_free(hcl_block *b) {
  if (b == NULL)
    return;
  free(b->type);
  for (size_t i = 0; i < b->nlabel; i++)
    free(b->labels[i]);
  free(b->labels);
  body_free(b->body);
  free(b);
}
void body_free(hcl_body *b) {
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
