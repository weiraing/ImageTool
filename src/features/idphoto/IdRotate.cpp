#include "features/idphoto/IdRotate.h"

#include "features/superres/Onnx.h"
#include "features/superres/Pipelines.h"
#include "features/superres/SuperRes.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <QPainter>
#include <QTransform>

#include <algorithm>
#include <cmath>

namespace algo {

QImage rotateArbitrary(const QImage &src, double degrees)
{
    return rotateArbitrary(src, degrees, src.isNull() ? QRgb(0) : src.pixel(0, 0));
}

QImage rotateArbitrary(const QImage &src, double degrees, QRgb fill)
{
    if (src.isNull() || degrees == 0.0)
        return src;
    QImage img = src;
    if (img.format() != QImage::Format_ARGB32)
        img = img.convertToFormat(QImage::Format_ARGB32);
    QTransform t;
    t.rotate(degrees);
    const QImage rot = img.transformed(t, Qt::SmoothTransformation);
    QImage out(rot.size(), QImage::Format_ARGB32);
    out.fill(fill);   // 出界角补底：任意角度 = 源图 (0,0) 色（自定）；自动倾斜矫正 = 纯白（原版实测）
    {
        QPainter p(&out);
        p.drawImage(0, 0, rot);   // 不透明主体 source-over 恒等于源，只让抗锯齿边混底色
    }
    return out;
}

// 自动倾斜矫正：RetinaFace 五点的眼线角（左眼 → 右眼向量取负 = 拉平眼线）。
// 模型/运行时定位口径同 IdMatting::aiMatteFor（defaultModelRoots + 程序目录运行时）。
DeskewResult autoDeskewFace(const QImage &src)
{
    DeskewResult r;
    if (src.isNull())
        return r;
    if (!superres::OnnxSession::loadRuntime(QCoreApplication::applicationDirPath()))
        return r;   // 运行时缺失 = 失败口径（上层弹「自动倾斜矫正失败」框）
    QString modelsDir;
    for (const QString &root : superres::defaultModelRoots()) {
        if (QFileInfo::exists(root + QStringLiteral("/face/detection_Resnet50_Final.onnx"))) {
            modelsDir = root;
            break;
        }
    }
    if (modelsDir.isEmpty())
        return r;
    superres::FaceLandmarks lm;
    QString err;
    // 人脸检测强制 CPU（DirectML 上静默产出错误结果，superres 内注）
    if (!superres::detectFaceLandmarks(modelsDir, src, lm, err) || lm.points.size() < 2)
        return r;
    const auto &L = lm.points[0];
    const auto &R = lm.points[1];
    const double angle = qRadiansToDegrees(std::atan2(R[1] - L[1], R[0] - L[0]));
    r.ok = true;
    r.deg = -angle;   // 眼线顺时针偏（正角）→ 矫正 = 逆时针（负角），正 = 顺时针口径
    return r;
}

} // namespace algo
