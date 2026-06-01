/* Unit test for c-hcl. Build with ASan:
 *   clang -I.. -O0 -g -fsanitize=address ../hcl.c hcl_test.c -o hcl_test && ./hcl_test
 */
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "hcl.h"

static int failures = 0;
static void check(const char *name, bool ok) {
  if (!ok) {
    fprintf(stderr, "FAIL: %s\n", name);
    failures++;
  } else {
    fprintf(stderr, "ok:   %s\n", name);
  }
}

static hcl_doc *parse(const char *s) { return hcl_parse(s, strlen(s), NULL, 0); }

/* parse expecting failure; returns true if it failed and the error mentions
 * a line number. */
static bool parse_fails(const char *s) {
  char err[256] = "";
  hcl_doc *d = hcl_parse(s, strlen(s), err, sizeof(err));
  if (d != NULL) {
    hcl_free(d);
    return false;
  }
  return strstr(err, "line") != NULL; /* error message populated */
}

int main(void) {
  const char *src = "name = \"demo\"\n"
                    "count = 3\n"
                    "ratio = -2.5\n"
                    "enabled = true\n"
                    "disabled = false\n"
                    "nothing = null\n"
                    "tags = [\"a\", \"b\", \"c\",]\n" /* trailing comma */
                    "ports = [80, 443]\n"
                    "empty = []\n"
                    "# comment\n"
                    "service \"web\" \"primary\" {\n"
                    "  port = 8080\n"
                    "  upstream { host = \"10.0.0.1\" }\n"
                    "}\n"
                    "service \"db\" {\n"
                    "  port = 5432\n"
                    "}\n";
  hcl_doc *doc = parse(src);
  check("parses", doc != NULL);
  const hcl_body *root = hcl_doc_root(doc);

  /* scalar attributes */
  check("string attr", strcmp(hcl_value_string(hcl_body_attr(root, "name")), "demo") == 0);
  double d;
  check("number attr", hcl_value_number(hcl_body_attr(root, "count"), &d) && d == 3);
  check("negative number", hcl_value_number(hcl_body_attr(root, "ratio"), &d) && d == -2.5);
  bool bv;
  check("bool true", hcl_value_bool(hcl_body_attr(root, "enabled"), &bv) && bv);
  check("bool false", hcl_value_bool(hcl_body_attr(root, "disabled"), &bv) && !bv);
  check("null kind", hcl_value_kind(hcl_body_attr(root, "nothing")) == HCL_NULL);

  /* lists */
  const hcl_value *tags = hcl_body_attr(root, "tags");
  check("list count (trailing comma)", hcl_value_list_count(tags) == 3);
  check("list[0]", strcmp(hcl_value_string(hcl_value_list_at(tags, 0)), "a") == 0);
  check("list[2]", strcmp(hcl_value_string(hcl_value_list_at(tags, 2)), "c") == 0);
  check("list oob", hcl_value_list_at(tags, 3) == NULL);
  const hcl_value *ports = hcl_body_attr(root, "ports");
  check("num list[1]", hcl_value_number(hcl_value_list_at(ports, 1), &d) && d == 443);
  check("empty list", hcl_value_list_count(hcl_body_attr(root, "empty")) == 0);

  /* blocks + labels + nesting */
  check("service block count", hcl_body_block_count(root, "service") == 2);
  check("total block count", hcl_body_block_count(root, NULL) == 2);
  const hcl_block *web = hcl_body_block_at(root, "service", 0);
  check("block type", strcmp(hcl_block_type(web), "service") == 0);
  check("block 2 labels", hcl_block_label_count(web) == 2);
  check("label 0", strcmp(hcl_block_label(web, 0), "web") == 0);
  check("label 1", strcmp(hcl_block_label(web, 1), "primary") == 0);
  check("label oob", hcl_block_label(web, 2) == NULL);
  const hcl_body *web_body = hcl_block_body(web);
  check("nested port", hcl_value_number(hcl_body_attr(web_body, "port"), &d) && d == 8080);
  const hcl_block *up = hcl_body_block_at(web_body, "upstream", 0);
  check("nested block", up != NULL);
  check("deeply nested attr",
        strcmp(hcl_value_string(hcl_body_attr(hcl_block_body(up), "host")), "10.0.0.1") == 0);
  const hcl_block *db = hcl_body_block_at(root, "service", 1);
  check("2nd block label", strcmp(hcl_block_label(db, 0), "db") == 0);
  check("block oob", hcl_body_block_at(root, "service", 2) == NULL);
  check("missing block type", hcl_body_block_at(root, "nope", 0) == NULL);

  /* missing attr / wrong-type accessors */
  check("missing attr", hcl_body_attr(root, "nope") == NULL);
  check("string of number is NULL", hcl_value_string(hcl_body_attr(root, "count")) == NULL);
  check("number of string fails", !hcl_value_number(hcl_body_attr(root, "name"), &d));
  check("bool of string fails", !hcl_value_bool(hcl_body_attr(root, "name"), &bv));
  check("list count of scalar", hcl_value_list_count(hcl_body_attr(root, "name")) == 0);
  hcl_free(doc);

  /* comment styles and string escapes */
  {
    hcl_doc *c = parse("// line comment\n"
                       "/* block\n   comment */\n"
                       "msg = \"tab\\there\\nnl \\\"q\\\" \\\\bs \\zliteral\"\n");
    check("comments parse", c != NULL);
    const char *m = hcl_value_string(hcl_body_attr(hcl_doc_root(c), "msg"));
    check("escapes decoded", m != NULL && strcmp(m, "tab\there\nnl \"q\" \\bs zliteral") == 0);
    hcl_free(c);

    /* \r escape and a string spanning a real newline (lexer line tracking). */
    hcl_doc *c2 = parse("a = \"x\\ry\"\nb = \"line1\nline2\"\n");
    const hcl_body *r2 = hcl_doc_root(c2);
    check("cr escape", strcmp(hcl_value_string(hcl_body_attr(r2, "a")), "x\ry") == 0);
    check("multiline string",
          strcmp(hcl_value_string(hcl_body_attr(r2, "b")), "line1\nline2") == 0);
    hcl_free(c2);
  }

  /* accessor NULL/edge safety */
  check("kind helpers on NULL",
        hcl_value_list_count(NULL) == 0 && hcl_value_list_at(NULL, 0) == NULL);
  check("block accessors on NULL", hcl_block_type(NULL) == NULL &&
                                       hcl_block_label_count(NULL) == 0 &&
                                       hcl_block_body(NULL) == NULL);

  /* empty document is valid */
  {
    hcl_doc *e = parse("\n  # only a comment\n");
    check("empty doc", e != NULL && hcl_body_block_count(hcl_doc_root(e), NULL) == 0);
    hcl_free(e);
  }

  /* NULL-safety */
  check("free NULL", (hcl_free(NULL), true));
  check("root of NULL", hcl_doc_root(NULL) == NULL);
  check("attr of NULL body", hcl_body_attr(NULL, "x") == NULL);

  /* error cases */
  check("err: unterminated string", parse_fails("a = \"x"));
  check("err: stray brace", parse_fails("}"));
  check("err: expected value (eof)", parse_fails("a ="));
  check("err: expected value (brace)", parse_fails("a = }"));
  check("err: expected name", parse_fails("= 1"));
  check("err: bad ident value", parse_fails("a = bogus"));
  check("err: list missing close", parse_fails("a = [1, 2"));
  check("err: list bad sep", parse_fails("a = [1 2]"));
  check("err: block missing brace", parse_fails("blk \"x\""));
  check("err: unterminated block", parse_fails("blk { a = 1"));
  check("err: invalid token", parse_fails("a = @"));
  check("err: bare minus", parse_fails("a = -"));

  /* over-long tokens -> lexer error */
  {
    char big[2048];
    memset(big, 'a', sizeof(big));
    big[sizeof(big) - 1] = '\0';
    char buf[2200];
    snprintf(buf, sizeof(buf), "a = \"%s\"", big);
    check("err: string too long", parse_fails(buf));
    snprintf(buf, sizeof(buf), "%s = 1", big);
    check("err: ident too long", parse_fails(buf));
    memset(big, '9', sizeof(big));
    big[sizeof(big) - 1] = '\0';
    snprintf(buf, sizeof(buf), "a = %s", big);
    check("err: number too long", parse_fails(buf));
  }

#ifdef HCL_FAULT_INJECT
  /* Sweep allocation failures across a complex parse: every site must be
   * handled gracefully (NULL, no leak under ASan). */
  {
    extern int hcl_alloc_budget;
    const char *complex = "a = \"x\"\n"
                          "list = [1, 2, 3]\n"
                          "blk \"label\" { nested = true items = [\"y\", \"z\"] }\n";
    int ok = 0, failed = 0;
    for (int k = 0; k < 300; k++) {
      hcl_alloc_budget = k;
      hcl_doc *dd = hcl_parse(complex, strlen(complex), NULL, 0);
      if (dd != NULL) {
        ok++;
        hcl_free(dd);
      } else {
        failed++;
      }
    }
    hcl_alloc_budget = -1;
    check("alloc-fault sweep saw failures", failed > 0);
    check("alloc-fault sweep eventually succeeds", ok > 0);
  }
#endif

  if (failures == 0) {
    fprintf(stderr, "\nAll c-hcl tests passed.\n");
    return 0;
  }
  fprintf(stderr, "\n%d c-hcl test(s) FAILED.\n", failures);
  return 1;
}
