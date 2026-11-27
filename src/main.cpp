#include <QApplication>
#include <QStyleFactory>
#include "MainWindow.h"

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    QApplication::setApplicationName("katool");
    QApplication::setApplicationVersion("0.1.0");

    if (auto *f = QStyleFactory::create("Fusion"))
        QApplication::setStyle(f);

    MainWindow w;
    w.show();
    return app.exec();
}
