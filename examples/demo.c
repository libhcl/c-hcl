/* Minimal c-hcl demo: parse a file and print its top-level attributes and
 * blocks.  build:  make example   run:  ./examples/demo policy.hcl  */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "hcl.h"

static void print_value(const hcl_value *v) {
  double n;
  bool b;
  switch (hcl_value_kind(v)) {
  case HCL_STRING:
    printf("\"%s\"", hcl_value_string(v));
    break;
  case HCL_NUMBER:
    hcl_value_number(v, &n);
    printf("%g", n);
    break;
  case HCL_BOOL:
    hcl_value_bool(v, &b);
    printf("%s", b ? "true" : "false");
    break;
  case HCL_NULL:
    printf("null");
    break;
  case HCL_LIST:
    printf("[");
    for (size_t i = 0; i < hcl_value_list_count(v); i++) {
      if (i)
        printf(", ");
      print_value(hcl_value_list_at(v, i));
    }
    printf("]");
    break;
  }
}

int main(int argc, char **argv) {
  if (argc != 2) {
    fprintf(stderr, "usage: %s FILE.hcl\n", argv[0]);
    return 2;
  }
  FILE *fp = fopen(argv[1], "rb");
  if (!fp) {
    perror("fopen");
    return 1;
  }
  fseek(fp, 0, SEEK_END);
  long sz = ftell(fp);
  rewind(fp);
  char *data = malloc((size_t)sz + 1);
  size_t got = fread(data, 1, (size_t)sz, fp);
  fclose(fp);
  data[got] = '\0';

  char err[256];
  hcl_doc *doc = hcl_parse(data, got, err, sizeof(err));
  free(data);
  if (!doc) {
    fprintf(stderr, "%s\n", err);
    return 1;
  }

  const hcl_body *root = hcl_doc_root(doc);
  for (size_t i = 0; i < hcl_body_block_count(root, NULL); i++) {
    const hcl_block *blk = hcl_body_block_at(root, NULL, i);
    printf("block %s", hcl_block_type(blk));
    for (size_t j = 0; j < hcl_block_label_count(blk); j++)
      printf(" \"%s\"", hcl_block_label(blk, j));
    printf(" { ... }\n");
  }
  hcl_free(doc);
  return 0;
}
