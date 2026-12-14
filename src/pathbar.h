#pragma once

#include <QWidget>

class QComboBox;
class QToolButton;

class PathBar : public QWidget {
    Q_OBJECT

public:
    enum class Mode {
        Folder,
        File
    };

    explicit PathBar(Mode mode, QWidget *parent = nullptr);

    void setPath(const QString &path);
    QString path() const;
    void setPlaceholderText(const QString &text);
    void setEnabledControls(bool enabled);

    Mode mode() const { return m_mode; }

signals:
    void pathActivated(const QString &path);
    void browseRequested();
    void upRequested();
    void refreshRequested();

private:
    void activateCurrentText();

    Mode m_mode;
    QComboBox *m_combo = nullptr;
    QToolButton *m_upButton = nullptr;
    QToolButton *m_browseButton = nullptr;
    QToolButton *m_refreshButton = nullptr;
};
