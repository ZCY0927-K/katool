#pragma once
#include <QDialog>

class Store;
struct ApiProfile;
class QListWidget;
class QLineEdit;
class QPlainTextEdit;
class QCheckBox;
class QToolButton;

class ApiSettingsDialog : public QDialog {
    Q_OBJECT
public:
    explicit ApiSettingsDialog(Store *store, QWidget *parent = nullptr);

private slots:
    void onSelectionChanged();
    void onNew();
    void onDelete();
    bool onSave();
    void onToggleKeyVisibility(bool show);
    void markDirty();

private:
    void refreshList(int selectId = -1);
    void loadIntoForm(const ApiProfile &p);
    void clearForm();
    ApiProfile formToProfile() const;
    void selectIdInList(int id);

    Store *m_store = nullptr;
    QListWidget    *m_list         = nullptr;
    QLineEdit      *m_name         = nullptr;
    QLineEdit      *m_baseUrl      = nullptr;
    QLineEdit      *m_model        = nullptr;
    QLineEdit      *m_apiKey       = nullptr;
    QToolButton    *m_eyeBtn       = nullptr;
    QLineEdit      *m_headerName   = nullptr;
    QLineEdit      *m_headerPrefix = nullptr;
    QLineEdit      *m_bodyField    = nullptr;
    QPlainTextEdit *m_extraHeaders = nullptr;
    QCheckBox      *m_enabled      = nullptr;
    int  m_currentId = -1;
    bool m_dirty     = false;
    bool m_loading   = false;
};
