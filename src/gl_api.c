#define LWGL_NO_MACROS
#include "gl_api.h"
#define LWGL_DEF(ret, name, args) PFN_##name lw_##name;
LWGL_FUNCS(LWGL_DEF)
#undef LWGL_DEF
int lwgl_load(void *(*getproc)(const char *name))
{
    int ok = 1;
#define LWGL_GET(ret, name, args) lw_##name = (PFN_##name)getproc(#name); if (!lw_##name) ok = 0;
    LWGL_FUNCS(LWGL_GET)
#undef LWGL_GET
    return ok;
}
