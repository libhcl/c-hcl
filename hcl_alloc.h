#ifndef C_HCL_ALLOC_H
#define C_HCL_ALLOC_H

/* Test-only allocation fault injection (used by hcl.c). hcl_alloc_budget < 0
 * disables; otherwise the (budget+1)-th allocation fails once. The storage for
 * hcl_alloc_budget is defined in hcl.c. */
#ifdef HCL_FAULT_INJECT
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

extern int hcl_alloc_budget;

static inline bool hcl__should_fail(void) {
  if (hcl_alloc_budget < 0)
    return false;
  if (hcl_alloc_budget == 0) {
    hcl_alloc_budget = -1;
    return true;
  }
  hcl_alloc_budget--;
  return false;
}
static inline void *hcl__calloc(size_t a, size_t b) {
  return hcl__should_fail() ? NULL : calloc(a, b);
}
static inline void *hcl__realloc(void *p, size_t n) {
  return hcl__should_fail() ? NULL : realloc(p, n);
}
static inline char *hcl__strdup(const char *s) { return hcl__should_fail() ? NULL : strdup(s); }
#define calloc hcl__calloc
#define realloc hcl__realloc
#define strdup hcl__strdup
#endif /* HCL_FAULT_INJECT */

#endif /* C_HCL_ALLOC_H */
