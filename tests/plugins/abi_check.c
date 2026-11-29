/* SKT A1, A2: the C ABI headers alone as C99 (-Wall -Wextra -Werror -pedantic), every
   layout value of sdk/abi-layout.json checked at compile time. */
#include <obc/plugin_gpu.h>

#include <stddef.h>

#include "abi_asserts.h"

int obc_abi_check_c(void);
int obc_abi_check_c(void)
{
    OBCStr s = OBC_STR("ok");
    return (int)s.len;
}
