/* liblqr 的 glib 依赖垫片。
 *
 * 上游 lqr/ 只用到 glib 的极浅一层：内存分配、原子整数、类型别名和几个宏。
 * 这里按 glib 2.x 的同名语义补齐，让 liblqr 能在不引入 glib 的前提下编进本工程。
 * 只覆盖上游实际用到的符号；新增用法请同步补这里。
 */
#ifndef LQR_GLIB_COMPAT_H
#define LQR_GLIB_COMPAT_H

#include <float.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#ifdef __cplusplus
#define G_BEGIN_DECLS extern "C" {
#define G_END_DECLS }
#else
#define G_BEGIN_DECLS
#define G_END_DECLS
#endif

typedef int gint;
typedef unsigned int guint;
typedef long glong;
typedef unsigned long gulong;
typedef char gchar;
typedef unsigned char guchar;
typedef float gfloat;
typedef double gdouble;
typedef int gboolean;
typedef void *gpointer;
typedef const void *gconstpointer;
typedef gulong gsize;

typedef int8_t gint8;
typedef uint8_t guint8;
typedef int16_t gint16;
typedef uint16_t guint16;
typedef int32_t gint32;
typedef uint32_t guint32;
typedef int64_t gint64;
typedef uint64_t guint64;

#ifndef TRUE
#define TRUE 1
#endif
#ifndef FALSE
#define FALSE 0
#endif

#ifndef MIN
#define MIN(a, b) (((a) < (b)) ? (a) : (b))
#endif
#ifndef MAX
#define MAX(a, b) (((a) > (b)) ? (a) : (b))
#endif
#ifndef ABS
#define ABS(a) (((a) < 0) ? -(a) : (a))
#endif

#define G_MAXFLOAT FLT_MAX

/* glib 用 do{}while(0) 包多语句宏；G_STMT_START/END 就是它的外壳 */
#define G_STMT_START do
#define G_STMT_END while (0)

#define G_GNUC_DEPRECATED

/* glib 的 g_try_new/g_try_new0：失败返回 NULL（不 abort），语义同 malloc/calloc */
#define g_try_new(type, n) ((type *) malloc(sizeof(type) * (size_t) (n)))
#define g_try_new0(type, n) ((type *) calloc((size_t) (n), sizeof(type)))

void g_free(void *mem);
gsize g_strlcpy(gchar *dest, const gchar *src, gsize dest_size);
void g_usleep(gulong microseconds);

gint g_atomic_int_get(const gint *atomic);
void g_atomic_int_set(gint *atomic, gint newval);
void g_atomic_int_inc(gint *atomic);
gint g_atomic_int_add(gint *atomic, gint val);

#endif /* LQR_GLIB_COMPAT_H */
