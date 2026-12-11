/* glib 兼容层的函数实现（语义对齐 glib 2.x 同名函数）。 */
#include "lqr_glib_compat.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <time.h>
#endif

void g_free(void *mem)
{
    free(mem);
}

/* glib 返回 src 长度（不含结尾 0）；永远补 0 截断 */
gsize g_strlcpy(gchar *dest, const gchar *src, gsize dest_size)
{
    const gsize len = strlen(src);
    if (dest_size > 0) {
        const gsize n = len < dest_size - 1 ? len : dest_size - 1;
        memcpy(dest, src, n);
        dest[n] = '\0';
    }
    return len;
}

void g_usleep(gulong microseconds)
{
#ifdef _WIN32
    Sleep((DWORD) (microseconds / 1000));
#else
    struct timespec ts;
    ts.tv_sec = (time_t)(microseconds / 1000000);
    ts.tv_nsec = (long)(microseconds % 1000000) * 1000;
    nanosleep(&ts, NULL);
#endif
}

gint g_atomic_int_get(const gint *atomic)
{
    return __atomic_load_n(atomic, __ATOMIC_SEQ_CST);
}

void g_atomic_int_set(gint *atomic, gint newval)
{
    __atomic_store_n(atomic, newval, __ATOMIC_SEQ_CST);
}

void g_atomic_int_inc(gint *atomic)
{
    (void)__atomic_add_fetch(atomic, 1, __ATOMIC_SEQ_CST);
}

gint g_atomic_int_add(gint *atomic, gint val)
{
    return __atomic_fetch_add(atomic, val, __ATOMIC_SEQ_CST);
}
