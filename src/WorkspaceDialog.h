#pragma once
#include <QDialog>

class Store;
struct Workspace;
class QLineEdit;
class QPlainTextEdit;
class QComboBox;
class QPushButton;

class WorkspaceDialog : public QDialog {
    Q_OBJECT
public:
    explicit WorkspaceDialog(Store *store, QWidget *parent = nullptr);
    void      setWorkspace(const Workspace &w);
    Workspace workspace() const;

private slots:
    void onBrowse();
    void onAccept();

private:
    Store          *m_store = nullptr;
    int             m_id    = -1;
    QLineEdit      *m_name         = nullptr;
    QLineEdit      *m_folder       = nullptr;
    QPushButton    *m_browse       = nullptr;
    QPlainTextEdit *m_systemPrompt = nullptr;
    QComboBox      *m_profileCombo = nullptr;
};
