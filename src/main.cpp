#include <cstdio>
#include <QApplication>
#include <QFile>
#include <QFileInfo>
#include <QStringList>

#include "core/config/AppConfig.h"
#include "app/Language.h"
#include "app/MainWindow.h"
#include "ui/Theme.h"

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("ImageTool"));
    QApplication::setOrganizationName(QStringLiteral("ImageTool"));

    // 配置 / 数据 / 缓存一律落在软件运行目录下（便携化，不写注册表）。
    // 必须在 Theme::apply 之前 —— 主题的箭头位图就缓存到 cache/theme。
    AppConfig::ensureDirs();

    // 翻译器要在建窗口之前装好（中文是源语言，默认这里什么都不做）
    Language::install(app);

    Theme::apply(&app);

    MainWindow window;
    window.show();

    QStringList files;
    const QStringList args = QApplication::arguments().mid(1);
    for (const QString &a : args) {
        QFileInfo fi(a);
        if (fi.exists())
            files << fi.absoluteFilePath();
    }
    if (!files.isEmpty())
        window.openFiles(files);

    return app.exec();
}
