#pragma once
#include <QPlainTextEdit>

class ChatInput : public QPlainTextEdit {
    Q_OBJECT
public:
    explicit ChatInput(QWidget *parent = nullptr);

signals:
    void submitRequested();

protected:
    void keyPressEvent(QKeyEvent *e) override;
};
