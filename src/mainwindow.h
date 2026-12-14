#pragma once

#include <QList>
#include <QMainWindow>
#include <QUrl>

#include "comparetype.h"

class QAction;
class QSplitter;
class SessionTree;
class WelcomeWidget;

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(QWidget *parent = nullptr);

private slots:
    void createSession(CompareType type);
    void openSession(const QString &title, const QString &leftPath, const QString &rightPath);
    void handlePathsDropped(const QList<QUrl> &urls);

private:
    void setupCentralArea();
    void setupMenus();

    SessionTree *m_sessionTree = nullptr;
    WelcomeWidget *m_welcome = nullptr;
    QSplitter *m_splitter = nullptr;
};
