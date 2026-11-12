#include <QDir>
#include <QCoreApplication>
#include <QFileInfo>
#include <QImage>
#include <QTextStream>

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    const QString gateCfgDir = QDir::tempPath() + "/imtool_gate_"
        + QString::number(QCoreApplication::applicationPid());
    qputenv("IMTOOL_CONFIG_DIR", gateCfgDir.toLocal8Bit());
    QDir().mkpath(gateCfgDir);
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
