// The Scene Editor's Snap button (specs/ui/scene-editor-snapshot.md): a
// dialog for the image's name, size and format; the image goes into the
// asset-server folder last shown in the Server panel.
#pragma once

#include <QDialog>
#include <QImage>
#include <QSize>

class QComboBox;
class QLabel;
class QLineEdit;
class QSpinBox;

namespace obc {

class SnapshotDialog : public QDialog
{
    Q_OBJECT
public:
    // `outputSize`: the output format's size (the "Full" choice); `folder` the
    // destination shown in the dialog.
    SnapshotDialog(QSize outputSize, const QString &folder, const QString &defaultName, QWidget *parent = nullptr);

    QString name() const;
    QSize imageSize() const;
    bool rgba() const;

    // SS§3: the premultiplied RGBA8 frame → the stored image: RGBA un-premultiplied
    // (straight alpha, the key), RGB opaque (the frame over black).
    static QImage toStored(const QImage &premultiplied, bool rgba);
    // SS§2: the size choices for an output size (full, ½, ¼, ⅛; at least 1 × 1).
    static QList<QSize> sizeChoices(QSize outputSize);

    void accept() override;

private:
    void updateCustom();

    QSize m_output;
    QLineEdit *m_name = nullptr;
    QComboBox *m_size = nullptr, *m_format = nullptr;
    QSpinBox *m_width = nullptr, *m_height = nullptr;
};

} // namespace obc
