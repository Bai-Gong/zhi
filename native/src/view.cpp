#include "view.hpp"
#include <QPainter>
#include <QQuickWindow>
#include <QWheelEvent>
#include <cmath>

PaperView::PaperView() {
  setAcceptedMouseButtons(Qt::LeftButton | Qt::MiddleButton);
  setFlag(ItemIsFocusScope, false);
  setActiveFocusOnTab(true);
}
PaperView::~PaperView() {
  if (valid)
    *valid = false;
}
void PaperView::setShelf(Shelf *next) {
  if (library == next)
    return;
  if (library)
    disconnect(library, nullptr, this, nullptr);
  library = next;
  if (library) {
    connect(next, &Shelf::currentChanged, this, [this] { rebuild(true); });
    connect(next, &Shelf::positionChanged, this, [this] {
      if (thumb < 0 && library->scale() != factor)
        rebuild(false);
    });
    connect(next, &Shelf::tileReady, this, [this](const Tile &t) {
      if (needed.contains(t))
        polish();
    });
    connect(next, &Shelf::navigate, this, &PaperView::navigate);
    connect(next, &Shelf::selectionChanged, this, [this] { polish(); });
    connect(next, &Shelf::found, this, [this] { polish(); });
  }
  rebuild(true);
  emit shelfChanged();
}
void PaperView::setThumbnail(int index) {
  if (thumb == index)
    return;
  thumb = index;
  setAcceptedMouseButtons(thumb < 0 ? Qt::LeftButton | Qt::MiddleButton
                                    : Qt::NoButton);
  setActiveFocusOnTab(thumb < 0);
  rebuild(true);
  emit thumbChanged();
}
int PaperView::at(double y) const {
  if (boxes.isEmpty())
    return -1;
  auto it = std::lower_bound(
      boxes.cbegin(), boxes.cend(), y,
      [](const QRectF &box, double point) { return box.bottom() < point; });
  return qMin(int(it - boxes.cbegin()), int(boxes.size()) - 1);
}
QTransform PaperView::mapping(int p) const {
  auto box = boxes[p];
  auto page = library->book()->pages[thumb < 0 ? p : thumb];
  QTransform t;
  t.translate(box.left() - xOffset, box.top() - yOffset);
  t.scale(factor, factor);
  return page.transform() * t;
}
void PaperView::rebuild(bool reset) {
  if (valid)
    *valid = false;
  valid = std::make_shared<std::atomic_bool>(true);
  const int anchorPage = reset ? -1 : at(yOffset + height() / 2);
  QPointF point;
  if (anchorPage >= 0)
    point = (QPointF(xOffset + width() / 2, yOffset + height() / 2) -
             boxes[anchorPage].topLeft()) /
            factor;
  boxes.clear();
  needed.clear();
  visiblePages.clear();
  dragPage = -1;
  contentWidth = qMax(1., width());
  contentHeight = qMax(1., height());
  if (!library || !library->book() || thumb >= library->count() ||
      width() < 1 || height() < 1) {
    xOffset = yOffset = 0;
    emit moved();
    update();
    return;
  }
  const auto &pages = library->book()->pages;
  if (thumb >= 0) {
    const auto size = pages[thumb].displayed();
    factor = qMin(width() / size.width(), height() / size.height());
    boxes.append(QRectF((width() - size.width() * factor) / 2,
                        (height() - size.height() * factor) / 2,
                        size.width() * factor, size.height() * factor));
    scroll(0, 0);
    return;
  }
  factor = library->scale();
  double y = gap;
  for (const auto &page : pages) {
    QSizeF size = page.displayed() * factor;
    contentWidth = qMax(contentWidth, size.width() + 2 * gap);
    boxes.append(QRectF(QPointF(0, y), size));
    y += size.height() + gap;
  }
  contentHeight = qMax(contentHeight, y);
  for (auto &rect : boxes)
    rect.moveLeft((contentWidth - rect.width()) / 2);
  if (anchorPage >= 0 && anchorPage < boxes.size()) {
    auto pos = boxes[anchorPage].topLeft() + point * factor;
    scroll(pos.x() - width() / 2, pos.y() - height() / 2);
  } else {
    xOffset = (contentWidth - width()) / 2;
    navigate(library->page(), 0);
  }
}
void PaperView::navigate(int p, double y) {
  if (thumb >= 0 || p < 0 || p >= boxes.size())
    return;
  scroll(xOffset, boxes[p].top() + qMax(0., y * factor - height() * .3) - gap);
}
void PaperView::scroll(double x, double y) {
  xOffset = qBound(0., x, qMax(0., contentWidth - width()));
  yOffset = qBound(0., y, qMax(0., contentHeight - height()));
  emit moved();
  polish();
}
void PaperView::scrollTo(double x, double y) {
  scroll(x * contentWidth, y * contentHeight);
  if (library && thumb < 0)
    library->scrolled(at(yOffset + height() * .35));
}
void PaperView::fit(bool full) {
  if (!library || !library->book())
    return;
  const auto size = library->book()->pages[library->page()].displayed();
  double scale = (width() - 2 * gap) / size.width();
  if (full)
    scale = qMin(scale, (height() - 2 * gap) / size.height());
  library->zoom(scale);
  if (full)
    library->jump(library->page());
}
void PaperView::geometryChange(const QRectF &next, const QRectF &previous) {
  QQuickPaintedItem::geometryChange(next, previous);
  if (next.size() != previous.size())
    rebuild(false);
}
void PaperView::updatePolish() {
  visiblePages.clear();
  needed.clear();
  if (!library || !library->book() || boxes.isEmpty()) {
    update();
    return;
  }
  const auto *book = library->book();
  const double resolution =
      factor * (window() ? window()->effectiveDevicePixelRatio() : 1.);
  const QRectF viewport(0, 0, width(), height());
  constexpr int tileSize = 768;
  for (int i = at(yOffset);
       i < boxes.size() && boxes[i].top() < yOffset + height(); ++i) {
    int index = thumb < 0 ? i : thumb;
    if (index >= book->pages.size())
      break;
    const auto &page = book->pages[index];
    Sheet sheet{mapping(i), page.size, {}, page.patches, {}};
    auto area = sheet.matrix.inverted().mapRect(viewport).intersected(
        QRectF({}, page.size));
    QSize pixels(qMax(1, qRound(page.size.width() * resolution)),
                 qMax(1, qRound(page.size.height() * resolution)));
    double sx = pixels.width() / page.size.width(),
           sy = pixels.height() / page.size.height();
    for (int y = int(area.top() * sy) / tileSize * tileSize;
         y < area.bottom() * sy && y < pixels.height(); y += tileSize)
      for (int x = int(area.left() * sx) / tileSize * tileSize;
           x < area.right() * sx && x < pixels.width(); x += tileSize) {
        QRect clip(x, y, qMin(tileSize, pixels.width() - x),
                   qMin(tileSize, pixels.height() - y));
        Tile tile{book->id, page.source, pixels, clip};
        needed.insert(tile);
        auto image = library->request(tile, valid);
        if (!image.isNull())
          sheet.slices.append({image, QRectF(x / sx, y / sy, clip.width() / sx,
                                             clip.height() / sy)});
      }
    if (thumb < 0) {
      auto mark = [&](const Match &m, QColor color) {
        if (m.page == index)
          for (auto r : m.bounds)
            sheet.overlays.append({r, color});
      };
      int n = 0;
      for (const auto &m : library->results())
        mark(m, n++ == library->hit() ? QColor(244, 126, 29, 150)
                                      : QColor(255, 226, 62, 115));
      mark(library->selection(), QColor(59, 143, 221, 105));
    }
    visiblePages.append(std::move(sheet));
  }
  update();
}
void PaperView::paint(QPainter *p) {
  p->setRenderHint(QPainter::SmoothPixmapTransform);
  for (const auto &sheet : visiblePages) {
    p->save();
    p->setTransform(sheet.matrix, true);
    p->fillRect(QRectF({}, sheet.size), Qt::white);
    for (auto &s : sheet.slices)
      p->drawImage(s.rect, s.image);
    for (auto &patch : sheet.patches)
      patch.draw(*p);
    for (auto &o : sheet.overlays)
      p->fillRect(o.first, o.second);
    p->restore();
  }
}
void PaperView::wheelEvent(QWheelEvent *e) {
  if (thumb >= 0 || !library) {
    e->ignore();
    return;
  }
  if (e->modifiers() & Qt::ControlModifier) {
    library->zoom(factor * std::pow(1.1, e->angleDelta().y() / 120.));
  } else {
    auto d = e->pixelDelta().isNull() ? e->angleDelta() / 2 : e->pixelDelta();
    scrollTo((xOffset - d.x()) / contentWidth,
             (yOffset - d.y()) / contentHeight);
  }
  e->accept();
}
void PaperView::mousePressEvent(QMouseEvent *e) {
  forceActiveFocus();
  last = e->position();
  dragPage = at(last.y() + yOffset);
  if (dragPage < 0 || !library)
    return;
  anchor = mapping(dragPage).inverted().map(last);
  if (e->button() == Qt::LeftButton)
    library->select(dragPage, anchor, anchor);
}
void PaperView::mouseMoveEvent(QMouseEvent *e) {
  if (dragPage < 0 || !library)
    return;
  if (e->buttons() & Qt::MiddleButton) {
    auto d = last - e->position();
    scrollTo((xOffset + d.x()) / contentWidth,
             (yOffset + d.y()) / contentHeight);
  } else
    library->select(dragPage, anchor,
                    mapping(dragPage).inverted().map(e->position()));
  last = e->position();
}
void PaperView::mouseReleaseEvent(QMouseEvent *) { dragPage = -1; }
void PaperView::keyPressEvent(QKeyEvent *e) {
  if (!library)
    return;
  switch (e->key()) {
  case Qt::Key_Down:
    scrollTo(horizontal(), (yOffset + 60) / contentHeight);
    break;
  case Qt::Key_Up:
    scrollTo(horizontal(), (yOffset - 60) / contentHeight);
    break;
  case Qt::Key_Home:
    library->jump(0);
    break;
  case Qt::Key_End:
    library->jump(library->count() - 1);
    break;
  default:
    e->ignore();
    break;
  }
}
