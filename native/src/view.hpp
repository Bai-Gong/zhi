#pragma once
#include "shelf.hpp"
#include <QPointer>
#include <QQuickPaintedItem>
class PaperView : public QQuickPaintedItem {
  Q_OBJECT
  Q_PROPERTY(Shelf *shelf READ shelf WRITE setShelf NOTIFY shelfChanged)
  Q_PROPERTY(
      int thumbnail READ thumbnail WRITE setThumbnail NOTIFY thumbChanged)
  Q_PROPERTY(double vertical READ vertical NOTIFY moved)
  Q_PROPERTY(double proportion READ proportion NOTIFY moved)
  Q_PROPERTY(double horizontal READ horizontal NOTIFY moved)
  Q_PROPERTY(double fraction READ fraction NOTIFY moved)
public:
  PaperView();
  ~PaperView() override;
  void paint(QPainter *) override;
  void updatePolish() override;
  Shelf *shelf() const { return library; }
  void setShelf(Shelf *next);
  void setThumbnail(int index);
  int thumbnail() const { return thumb; }
  double vertical() const { return yOffset / contentHeight; }
  double horizontal() const { return xOffset / contentWidth; }
  double proportion() const { return qMin(1., height() / contentHeight); }
  double fraction() const { return qMin(1., width() / contentWidth); }
  Q_INVOKABLE void scrollTo(double x, double y);
  Q_INVOKABLE void fit(bool full);
signals:
  void shelfChanged();
  void thumbChanged();
  void moved();

protected:
  void geometryChange(const QRectF &, const QRectF &) override;
  void wheelEvent(QWheelEvent *) override;
  void mousePressEvent(QMouseEvent *) override;
  void mouseMoveEvent(QMouseEvent *) override;
  void mouseReleaseEvent(QMouseEvent *) override;
  void keyPressEvent(QKeyEvent *) override;

private:
  void rebuild(bool reset);
  void scroll(double x, double y);
  void navigate(int page, double y);
  int at(double y) const;
  QTransform mapping(int p) const;
  struct Slice {
    QImage image;
    QRectF rect;
  };
  struct Sheet {
    QTransform matrix;
    QSizeF size;
    QList<Slice> slices;
    QList<Patch> patches;
    QList<QPair<QRectF, QColor>> overlays;
  };
  QPointer<Shelf> library;
  QList<Sheet> visiblePages;
  QSet<Tile> needed;
  std::shared_ptr<std::atomic_bool> valid;
  int thumb = -1, dragPage = -1;
  QPointF anchor, last;
  double gap = 18, factor = 1, xOffset = 0, yOffset = 0, contentHeight = 1,
         contentWidth = 1;
  QList<QRectF> boxes;
};
