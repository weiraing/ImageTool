// 用法: thumb <输出目录> <最大宽度> <文件...>  生成 jpg 缩略图 thumb_<名>.jpg 于同目录
#include <QCoreApplication>
#include <QFileInfo>
#include <QImage>
#include <QTextStream>

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    QTextStream out(stdout);
    if (argc < 4) return 1;
    const QString dir = QString::fromLocal8Bit(argv[1]);
    const int maxW = atoi(argv[2]);
    for (int i = 3; i < argc; ++i) {
        const QString name = QString::fromLocal8Bit(argv[i]);
        QImage img(dir + "/" + name);
        if (img.isNull()) { out << "FAIL " << name << "\n"; continue; }
        img = img.scaled(maxW, maxW * 3, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        img.save(dir + "/thumb_" + QFileInfo(name).completeBaseName() + ".jpg", "JPG", 85);
        out << "OK " << name << "\n";
    }
    return 0;
}
