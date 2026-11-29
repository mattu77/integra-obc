// The Transformation editor's Screen Transformations section and the Face
// camera / Center to camera buttons (specs/ui/property-editors.md §3.2,
// specs/protocol/screen-transformations.md). The engine does the maths; this
// reads `DATA GET 1 0` and sends the screen commands, each in one undo step.
#pragma once

#include "model/PropertyModel.h"
#include "model/ScreenTransform.h"

#include <QObject>
#include <QPointer>

#include <functional>

class QToolButton;
class QLabel;

namespace obc {
class EngineController;
}

namespace obc::ui {

class EditorForm;
class NumberField;
class FieldLabel;

class ScreenSection : public QObject
{
    Q_OBJECT
public:
    // Builds the section's rows into the form's current section.
    ScreenSection(EditorForm *form, EngineController *engine, const QList<props::Target> &targets,
                  QObject *parent);

    // Face camera / Center to camera (the Rotation and Position rows' buttons).
    void faceCamera();
    void centerToCamera();
    bool faceCameraAvailable() const; // the original engine needs a view (ui §3.2)

    // Re-reads the section now (and is called after every model update).
    void read();
    // After a write or a camera change: re-read at 50 ms and 200 ms (ST§6).
    void readSoon();

    props::screen::Data data() const { return m_data; }
    // In-process automation (self-test).
    NumberField *boxField(int axis) const { return m_box[axis]; }
    NumberField *sizeField(int axis) const { return m_size[axis]; }
    int outputWidth() const { return m_outW; }

private:
    QString object() const; // "#c*TRANSFORMATION" of the single target
    bool single() const { return m_targets.size() == 1; }
    bool viewAvailable() const;
    // One undo step over the targets' transformations.
    void run(const QStringList &commands, const QString &label);
    void begin(const QString &label);
    void end();
    void update();
    void connectField(NumberField *f, int axis, std::function<QString(int, double)> cmd, const QString &label);

    QPointer<EditorForm> m_form;
    EngineController *m_engine;
    QList<props::Target> m_targets;
    props::screen::Data m_data;
    int m_outW = 1920, m_outH = 1080;
    bool m_outputRead = false;
    bool m_pairsChecked = false;
    bool m_swap = false;
    bool m_reading = false;
    bool m_gesture = false;

    NumberField *m_box[2] = {};
    NumberField *m_pivot[2] = {};
    NumberField *m_size[2] = {};
    FieldLabel *m_boxLabel = nullptr;
    FieldLabel *m_pivotLabel = nullptr;
    QList<QWidget *> m_widgets; // disabled while invalid
    QToolButton *m_alignPixel = nullptr;
    QToolButton *m_scaleImage = nullptr;
    QLabel *m_note = nullptr;
};

} // namespace obc::ui
