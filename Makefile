PREFIX ?= /usr/local
CFLAGS ?= -O2 -Wall -Wextra -pedantic

# AddressSanitizer is opt-in (its runtime dylib is not resolvable under every
# clang). Coverage uses llvm-profdata/llvm-cov; override with xcrun on macOS:
#   make cover LLVM_PROFDATA='xcrun llvm-profdata' LLVM_COV='xcrun llvm-cov'
SANITIZE ?=
LLVM_PROFDATA ?= llvm-profdata
LLVM_COV ?= llvm-cov
TEST_CFLAGS := -I. -O0 -g -Wall -Wextra -pedantic -DHCL_FAULT_INJECT
ifneq ($(strip $(SANITIZE)),)
TEST_CFLAGS += -fsanitize=$(SANITIZE)
endif
COVER_CFLAGS = $(TEST_CFLAGS) -fprofile-instr-generate -fcoverage-mapping

all: libhcl.a

hcl.o: hcl.c hcl.h
	$(CC) $(CFLAGS) -c hcl.c -o $@

libhcl.a: hcl.o
	$(AR) rcs $@ $^

.PHONY: example
example: examples/demo
examples/demo: examples/demo.c hcl.c hcl.h
	$(CC) $(CFLAGS) -I. examples/demo.c hcl.c -o $@

.PHONY: fmt
fmt:
	clang-format -i hcl.c hcl.h test/*.c examples/*.c

.PHONY: test
test:
	$(CC) $(TEST_CFLAGS) hcl.c test/hcl_test.c -o test/hcl_test
	./test/hcl_test

.PHONY: cover
cover:
	rm -f *.profraw *.profdata
	$(CC) $(COVER_CFLAGS) hcl.c test/hcl_test.c -o test/hcl_test
	LLVM_PROFILE_FILE=hcl.profraw ./test/hcl_test >/dev/null
	$(LLVM_PROFDATA) merge -sparse hcl.profraw -o hcl.profdata
	$(LLVM_COV) report ./test/hcl_test -instr-profile=hcl.profdata hcl.c

install: libhcl.a
	install -d "$(DESTDIR)$(PREFIX)/lib" "$(DESTDIR)$(PREFIX)/include"
	install -m644 libhcl.a "$(DESTDIR)$(PREFIX)/lib/"
	install -m644 hcl.h "$(DESTDIR)$(PREFIX)/include/"

.PHONY: clean
clean:
	rm -f *.o *.a test/hcl_test examples/demo *.profraw *.profdata
	rm -rf *.dSYM test/*.dSYM examples/*.dSYM
