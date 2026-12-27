// The curve editor and the colour ramp of the plugin pages (plugins/particles.md §6.2; the Container /
// Text FX ++ curves, the Wave envelope): the original's custom pages draw them in place of the curve
// strings. Keys are clicked in, dragged and deleted; the page commits the canonical string
// (PluginPageLayout's formatCurve / formatGradient) once per gesture and sends the drags live.
#pragma once

#include "model/PluginPageLayout.h"

#include <QWidget>

#include <optional>

class QCheckBox;
class QLabel;

namespace obc::ui {

class ColorWell;
class NumberField;

// One graph: series 0 (the curve, or the upper envelope) and optionally series 1 (the lower envelope).
// Fixed-end curves keep their first key at t 0 and their last at t 1; envelopes have free x ≥ 0.
class CurveGraph : public QWidget
{
    Q_OBJECT
public:
    explicit CurveGraph(QWidget *parent = nullptr);
    void setTitle(const QString &title);
    void setAxes(const props::CurveAxes &axes);
    // The x labels: "0.0 sec" … "<span> sec" (span > 0), else "0 %" … "100 %" (percent axes) or units.
    void setXSpan(double span);
    void setSeriesCount(int n);
    int seriesCount() const { return int(m_keys.size()); }
    // Ignored for the series being dragged.
    void setKeys(int series, const QList<props::CurveKey> &keys);
    QList<props::CurveKey> keys(int series) const { return m_keys.value(series); }
    // Envelopes: an edit of one series moves the matching key of the other to (x, −y).
    void setMirror(bool on) { m_mirror = on; }
    bool mirror() const { return m_mirror; }
    // The red time line (envelopes), in x units; none: not drawn.
    void setTimeLine(std::optional<double> x);
    // The wave drawn inside the envelope (wavelength in x units; 0: none).
    void setWaveLength(double len);
    int selectedSeries() const { return m_selSeries; }
    int selectedKey() const { return m_selKey; }
    void select(int series, int key);
    // Moves the selected key (the Position X / Y fields of the envelope).
    void moveSelected(std::optional<double> x, std::optional<double> y);
    // A key at (x, y) as a click adds it (one edit); false where none can go (outside the fixed ends).
    bool addKey(int series, double x, double y);
    void deleteSelectedKey() { deleteSelected(); }
    bool isEditing() const { return m_drag != Drag::None; }
    QSize sizeHint() const override { return {360, 150}; }
    QSize minimumSizeHint() const override { return {200, 110}; }
    // The plot area in widget pixels (tests).
    QRectF plotRect() const;
    QPointF toPixel(double x, double y) const;

signals:
    void editStarted(int series);
    void editing(int series, const QList<props::CurveKey> &keys); // a drag, live
    void edited(int series, const QList<props::CurveKey> &keys);  // committed: a drag's end, an added or deleted key
    void timeEditStarted();
    void timeEditing(double x);
    void timeEdited(double x);
    void selectionChanged();
    void textEditRequested(int series);
    void resetRequested(int series);

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;
    void contextMenuEvent(QContextMenuEvent *e) override;

private:
    enum class Drag { None, Key, Time };
    double xMax() const;
    double yLo() const;
    double yHi() const;
    QPointF fromPixel(QPointF p) const;
    std::pair<int, int> keyAt(QPointF p) const;
    int insertKey(int series, double x, double y); // the new key's index, -1 when none
    int seriesNear(QPointF p) const;
    void mirrorFrom(int series, int key);
    void deleteSelected();
    QString xLabel(double x) const;

    QString m_title;
    props::CurveAxes m_axes;
    double m_span = 0;
    QList<QList<props::CurveKey>> m_keys{{}};
    bool m_mirror = false;
    std::optional<double> m_time;
    double m_waveLength = 0;
    int m_selSeries = 0, m_selKey = -1;
    Drag m_drag = Drag::None;
    bool m_moved = false;
};

// The colour ramp: handles at the keys (left = birth, right = death), a click on the ramp adds a key with
// the colour there, a handle drags along the ramp (the end keys stay at 0 and 1), Delete removes it; the
// selected key's colour is the well below.
class GradientEditor : public QWidget
{
    Q_OBJECT
public:
    explicit GradientEditor(QWidget *parent = nullptr);
    void setKeys(const QList<props::ColorKey> &keys); // ignored while editing
    QList<props::ColorKey> keys() const { return m_keys; }
    bool isEditing() const;
    int selectedKey() const { return m_sel; }
    void select(int key);
    // A key at t with the ramp's colour there, as a click adds it (one edit).
    bool addKey(double t);
    // The selected key's colour (the well's OK), one edit.
    void setSelectedColor(double r, double g, double b);
    QRectF rampRect() const; // tests
    QSize sizeHint() const override { return {360, 64}; }

signals:
    void editStarted();
    void editing(const QList<props::ColorKey> &keys);
    void edited(const QList<props::ColorKey> &keys);
    void textEditRequested();
    void resetRequested();

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;
    void contextMenuEvent(QContextMenuEvent *e) override;
    void resizeEvent(QResizeEvent *e) override;

private:
    int handleAt(QPointF p) const;
    int insertKey(double t);
    double tAt(double x) const;
    void syncWell();

    QList<props::ColorKey> m_keys;
    int m_sel = 0;
    bool m_dragging = false;
    bool m_moved = false;
    ColorWell *m_well = nullptr;
};

// The Wave page's envelope: the graph with both envelopes and the time line, Mirror, and the selected
// break point's Position X / Y (the guide's Wave page).
class EnvelopeEditor : public QWidget
{
    Q_OBJECT
public:
    explicit EnvelopeEditor(QWidget *parent = nullptr);
    CurveGraph *graph() const { return m_graph; }
    QCheckBox *mirrorBox() const { return m_mirror; }
    void syncFields();

private:
    CurveGraph *m_graph = nullptr;
    QCheckBox *m_mirror = nullptr;
    NumberField *m_x = nullptr;
    NumberField *m_y = nullptr;
};

} // namespace obc::ui
