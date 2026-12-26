#pragma once
#include <QComboBox>
#include <QFormLayout>
#include <QHash>
#include <QLineEdit>
#include <QPushButton>
#include <QLabel>
#include <QListWidget>
#include <QMainWindow>
#include <QPointer>
#include <QProgressBar>
#include <QScrollArea>
#include <QSystemTrayIcon>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>
#include <functional>

#include "App.h"
#include "Recorder.h"
#include "WinUtil.h"

struct ActionDef { const char* id; const char* label; const char* key; };
extern const ActionDef kActions[];
extern const int kActionCount;

struct ThemeColor { const char* id; const char* label; const char* dark; const char* light; };
extern const ThemeColor kColors[];
extern const int kColorCount;

class MainWindow : public QMainWindow {
public:
    explicit MainWindow(App& app);
    ~MainWindow() override;
    void offerRecovery();

protected:
    void closeEvent(QCloseEvent* e) override;
    void changeEvent(QEvent* e) override;
    bool nativeEvent(const QByteArray& type, void* message, qintptr* result) override;

private:
    using Options = QList<QPair<QString, QString>>;  // rótulo, valor
    // Construção das páginas (Pages.cpp)
    QWidget* buildPage(int index);
    void homePage(QVBoxLayout* v);
    void recordingPage(QVBoxLayout* v);
    void capturePage(QVBoxLayout* v);
    void audioPage(QVBoxLayout* v);
    void replayPage(QVBoxLayout* v);
    void keybindsPage(QVBoxLayout* v);
    void appearancePage(QVBoxLayout* v);
    void performancePage(QVBoxLayout* v);
    void libraryPage(QVBoxLayout* v);
    void streamingPage(QVBoxLayout* v);
    void generalPage(QVBoxLayout* v);
    // Componentes ligados às configurações
    QFormLayout* group(QVBoxLayout* v, const QString& title);
    QComboBox* combo(QFormLayout* f, const QString& label, const std::string& key, const QString& fallback,
                     const Options& options, std::function<void()> then = {});
    void check(QFormLayout* f, const QString& label, const std::string& key, bool fallback,
               std::function<void()> then = {});
    void number(QFormLayout* f, const QString& label, const std::string& key, int fallback, int min, int max,
                std::function<void()> then = {});
    void folderRow(QFormLayout* f, const QString& label, const QString& kind);
    void meter(QFormLayout* f, const QString& label, AudioSource& source);
    QLabel* stat(QFormLayout* f, const QString& label, const char* id);
    QPushButton* button(QLayout* l, const QString& text, std::function<void()> fn);

    void showPage(int index);
    void refresh() { QTimer::singleShot(0, this, [this] { showPage(nav_->currentRow()); }); }
    void refreshStats();
    void perform(const QString& action);
    void registerHotkeys();
    void applyTheme();
    void updateTray();
    void updatePreview();
    void openPreviewWindow(bool fullScreen);
    void takeScreenshot(bool region);
    bool selectRegion(const QRect& monitor, QRect& result);
    void fillLibrary();
    void probeNext();
    void quitApp();

    App& app_;
    Recorder recorder_;
    SystemStats stats_;
    QListWidget* nav_ = nullptr;
    QScrollArea* area_ = nullptr;
    QSystemTrayIcon* tray_ = nullptr;
    QTimer second_, meters_, preview_;
    QHash<QString, QPointer<QLabel>> labels_;
    QList<QPair<QPointer<QProgressBar>, AudioSource*>> bars_;
    QPointer<QLabel> previewLabel_, previewWindow_;
    QPointer<QTableWidget> table_;
    QPointer<QLineEdit> search_;
    QPointer<QComboBox> filter_;
    QStringList hotkeyErrors_, probeQueue_;
    QHash<QString, QStringList> mediaInfo_;
    bool probing_ = false, quitting_ = false, micFailed_ = false, systemFailed_ = false;
};
