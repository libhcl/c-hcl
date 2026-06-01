#ifndef C_HCL_HCL_H
#define C_HCL_HCL_H

#include <stdbool.h>
#include <stddef.h>

/*
 * c-hcl: a small, dependency-free parser for the declarative subset of HCL
 * native syntax -- bodies of attributes and (optionally labeled) blocks, whose
 * values are strings, numbers, booleans, null, or lists thereof. It does NOT
 * implement HCL expressions, interpolation, functions, heredocs, or
 * object-value literals; it is meant for configuration, not computation.
 *
 * Parse once into an immutable AST, walk it with the accessors, then free.
 *
 *   char err[256];
 *   hcl_doc *doc = hcl_parse(src, len, err, sizeof err);
 *   if (!doc) { fprintf(stderr, "%s\n", err); ... }
 *   const hcl_body *root = hcl_doc_root(doc);
 *   const hcl_value *v = hcl_body_attr(root, "name");
 *   if (v) puts(hcl_value_string(v));
 *   hcl_free(doc);
 */

typedef enum {
  HCL_STRING,
  HCL_NUMBER,
  HCL_BOOL,
  HCL_NULL,
  HCL_LIST,
} hcl_kind;

typedef struct hcl_value hcl_value;
typedef struct hcl_attr hcl_attr;
typedef struct hcl_block hcl_block;
typedef struct hcl_body hcl_body;
typedef struct hcl_doc hcl_doc;

// Parse HCL text. Returns NULL on error, writing a message into err (if err is
// non-NULL and errsz > 0). The returned document owns the whole AST.
hcl_doc *hcl_parse(const char *src, size_t len, char *err, size_t errsz);
void hcl_free(hcl_doc *doc);

// The top-level body of the document.
const hcl_body *hcl_doc_root(const hcl_doc *doc);

// --- body accessors ---

// First attribute named `name` in `body`, or NULL.
const hcl_value *hcl_body_attr(const hcl_body *body, const char *name);
// Number of blocks of the given type (NULL = every block).
size_t hcl_body_block_count(const hcl_body *body, const char *type);
// idx-th block of the given type (NULL = every block), or NULL if out of range.
const hcl_block *hcl_body_block_at(const hcl_body *body, const char *type, size_t idx);

// --- block accessors ---

const char *hcl_block_type(const hcl_block *b);
size_t hcl_block_label_count(const hcl_block *b);
const char *hcl_block_label(const hcl_block *b, size_t i);
const hcl_body *hcl_block_body(const hcl_block *b);

// --- value accessors ---

hcl_kind hcl_value_kind(const hcl_value *v);
// The string, or NULL if v is not HCL_STRING.
const char *hcl_value_string(const hcl_value *v);
// Writes the number to *out and returns true, or returns false if not a number.
bool hcl_value_number(const hcl_value *v, double *out);
// Writes the boolean to *out and returns true, or returns false if not a bool.
bool hcl_value_bool(const hcl_value *v, bool *out);
// List element count (0 if v is not a list).
size_t hcl_value_list_count(const hcl_value *v);
// i-th list element, or NULL if out of range / not a list.
const hcl_value *hcl_value_list_at(const hcl_value *v, size_t i);

#endif /* C_HCL_HCL_H */
