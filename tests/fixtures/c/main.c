#include <stdio.h>
#include "util/list.h"
#  include <sys/types.h> /* why */
#ifdef X
#include "only_x.h"
#endif
#include_next <limits.h>
#include CONFIG_FILE
// #include <not_an_import.h>
int f(void) {
#include "generated.inc"
  return "#include <not_an_import.h>"[0];
}
