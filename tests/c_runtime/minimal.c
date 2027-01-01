/* Unused parts of the runtime must also compile without warnings. */
#define EM_CONSTS 0
#define EM_ARGS 1
#include "runtime.c"

static struct EmConst em_consts[EM_CONSTS + 1] = {{0}};
static int em_main(Word *sp) {
  (void)sp;
  return 0;
}
