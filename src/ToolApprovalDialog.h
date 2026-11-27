#pragma once
#include <QDialog>
#include "ToolProtocol.h"

class QPlainTextEdit;
class QLineEdit;
class QLabel;
class QPushButton;

class ToolApprovalDialog : public QDialog {
    Q_OBJECT
public:
    enum Decision { Deny, AllowOnce };

    ToolApprovalDialog(const ToolCall &call, const QString &workspaceRoot,
                       QWidget *parent = nullptr);

    Decision decision() const { return m_decision; }
    QString  editedCommand() const;
    QString  editedCwd()     const;

private slots:
    void onRunClicked();
    void onDenyClicked();
    void revalidate();

private:
    void buildCommandUI();
    void buildFileUI();

    ToolCall  m_call;
    QString   m_workspaceRoot;
    Decision  m_decision = Deny;

    QPlainTextEdit *m_cmdEdit  = nullptr;
    QLineEdit      *m_cwdEdit  = nullptr;
    QLabel         *m_riskLbl  = nullptr;
    QPushButton    *m_runBtn   = nullptr;
};
