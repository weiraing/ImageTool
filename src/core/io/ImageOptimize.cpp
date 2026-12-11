#include "core/io/ImageOptimize.h"

#include <QFile>
#include <QFileInfo>
#include <QMutex>
#include <QMutexLocker>
#include <QSaveFile>

#include <csetjmp>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "jpeglib.h"
#include "optipng.h"

namespace {

// ---------------------------------------------------------------- OptiPNG

// 引擎的选项/统计全是文件级 static，一次只能有一个线程在用（批量处理是并发的）。
QMutex &optipngMutex()
{
    static QMutex mutex;
    return mutex;
}

// 四个回调都必须非空（opng_initialize 会检查）。界面里没有控制台，全部吞掉。
void sinkPrintf(const char *, ...) {}
void sinkControl(int) {}
void sinkProgress(unsigned long, unsigned long) {}
void sinkPanic(const char *) {}

// ---------------------------------------------------------------- libjpeg

struct JpegErrorMgr {
    jpeg_error_mgr pub;
    jmp_buf jump;
};

// libjpeg 的默认 error_exit 会 exit()，进程里不能让它接管：跳回 optimizeJpegFile 收尾。
void jpegOnError(j_common_ptr cinfo)
{
    auto *mgr = reinterpret_cast<JpegErrorMgr *>(cinfo->err);
    longjmp(mgr->jump, 1);
}

} // namespace

bool algo::optimizePngFile(const QString &path, int level)
{
    QFile probe(path);
    if (!probe.open(QIODevice::ReadOnly))
        return false;
    const qint64 before = probe.size();
    probe.close();
    if (before <= 0)
        return false;
    // OptiPNG 走 fopen：Windows 上只能吃本地 8 位编码，非 ASCII 路径在这层可能打不开 ——
    // 打不开就老实返回 false，原文件原样留着，不算失败。
    const QByteArray native = QFile::encodeName(path);

    QMutexLocker lock(&optipngMutex());

    opng_options options;
    std::memset(&options, 0, sizeof(options));
    options.optim_level = qBound(1, level, 7);
    options.interlace = -1;   // 保持源图的隔行方式，别自作主张改
    options.quiet = 1;
    options.preserve = 1;     // 时间戳等文件属性跟着走（keepFileDate 之后还会再钉一次）

    opng_ui ui;
    ui.printf_fn = sinkPrintf;
    ui.print_cntrl_fn = sinkControl;
    ui.progress_fn = sinkProgress;
    ui.panic_fn = sinkPanic;

    if (opng_initialize(&options, &ui) != 0)
        return false;
    const int rc = opng_optimize(native.constData());
    opng_finalize();
    if (rc != 0)
        return false;   // 引擎中途出错：它自己已经把原文件从备份恢复了

    const qint64 after = QFileInfo(path).size();
    return after > 0 && after < before;
}

bool algo::optimizeJpegFile(const QString &path)
{
    QFile in(path);
    if (!in.open(QIODevice::ReadOnly))
        return false;
    const QByteArray bytes = in.readAll();
    in.close();
    // SOI 是 0xFFD8；不是 JPEG 就直接放行（上层已经按后缀选过格式了，这里只是兜底）
    if (bytes.size() < 4 || quint8(bytes.at(0)) != 0xff || quint8(bytes.at(1)) != 0xd8)
        return false;

    jpeg_decompress_struct src;
    jpeg_compress_struct dst;
    JpegErrorMgr err;
    volatile bool srcReady = false;
    volatile bool dstReady = false;
    unsigned char *outBuf = nullptr;
    unsigned long outSize = 0;

    src.err = jpeg_std_error(&err.pub);
    err.pub.error_exit = jpegOnError;
    if (setjmp(err.jump) != 0) {
        if (dstReady)
            jpeg_destroy_compress(&dst);
        if (srcReady)
            jpeg_destroy_decompress(&src);
        std::free(outBuf);
        return false;
    }

    jpeg_create_decompress(&src);
    srcReady = true;
    dst.err = &err.pub;
    jpeg_create_compress(&dst);
    dstReady = true;

    // 内存进出：文件名可能是中文，走 stdio 会撞上 CRT 的窄字符路径。
    jpeg_mem_src(&src, reinterpret_cast<const unsigned char *>(bytes.constData()),
                 static_cast<unsigned long>(bytes.size()));
    // 所有 APPn / 注释段都先收下来，写的时候原样搬 —— 优化只碰熵编码表。
    for (int i = 0; i < 16; ++i)
        jpeg_save_markers(&src, JPEG_APP0 + i, 0xffff);
    jpeg_save_markers(&src, JPEG_COM, 0xffff);

    jpeg_read_header(&src, TRUE);
    jvirt_barray_ptr *coefs = jpeg_read_coefficients(&src);

    jpeg_copy_critical_parameters(&src, &dst);
    dst.optimize_coding = TRUE;
    jpeg_mem_dest(&dst, &outBuf, &outSize);
    jpeg_write_coefficients(&dst, coefs);
    for (jpeg_saved_marker_ptr marker = src.marker_list; marker; marker = marker->next)
        jpeg_write_marker(&dst, marker->marker, marker->data, marker->data_length);
    jpeg_finish_compress(&dst);
    jpeg_finish_decompress(&src);

    jpeg_destroy_compress(&dst);
    dstReady = false;
    jpeg_destroy_decompress(&src);
    srcReady = false;

    const bool smaller = outSize > 0 && qint64(outSize) < bytes.size();
    if (smaller) {
        // 走 QSaveFile：写一半失败也不会把已经压好的图弄没。
        QSaveFile out(path);
        const bool ok = out.open(QIODevice::WriteOnly)
                        && out.write(reinterpret_cast<const char *>(outBuf), qint64(outSize))
                               == qint64(outSize)
                        && out.commit();
        if (!ok) {
            std::free(outBuf);
            return false;
        }
    }
    std::free(outBuf);
    return smaller;
}
