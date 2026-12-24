#pragma once
#include <QCache>
#include <QImage>
#include <QPdfDocument>
#include <QSettings>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>
#include <QUrl>
#include <QVariant>
#include <atomic>
#include <memory>

struct Patch {
  QRectF rect;
  QColor color;
  QString text;
  QImage image;
  int fontSize = 14;
  bool bold = false;
  void draw(QPainter &p) const;
};
struct Page {
  int source;
  QSizeF size;
  int rotation = 0;
  QList<Patch> patches;
  QSizeF displayed() const { return rotation % 180 ? size.transposed() : size; }
  QTransform transform() const;
};
struct Match {
  int page;
  QList<QRectF> bounds;
};
struct Snapshot {
  QList<Page> pages;
  int page;
  quint64 revision;
};
struct Book {
  quint64 id = 0;
  QUrl url;
  QUrl preview;
  QVariantMap options;
  QList<Page> pages;
  QVariantList outline;
  int page = 0;
  double scale = 1;
  QList<Snapshot> past, future;
  quint64 revision = 0, saved = 0;
  qint64 fileSize = 0, modified = 0;
  QString name() const { return url.fileName(); }
};
struct Tile {
  quint64 book;
  int page;
  QSize size;
  QRect clip;
  bool operator==(const Tile &) const = default;
  friend size_t qHash(const Tile &t, size_t seed = 0) {
    return qHashMulti(seed, t.book, t.page, t.size, t.clip);
  }
};
QImage renderTile(QPdfDocument &doc, const Tile &tile);

class Shelf : public QObject {
  Q_OBJECT
  Q_PROPERTY(QVariantMap options MEMBER preferences NOTIFY preferencesChanged)
  Q_PROPERTY(bool converted READ converted NOTIFY currentChanged)
  Q_PROPERTY(bool canUndo READ canUndo NOTIFY currentChanged)
  Q_PROPERTY(bool canRedo READ canRedo NOTIFY currentChanged)
  Q_PROPERTY(bool saving READ saving NOTIFY savingChanged)
  Q_PROPERTY(bool dirty READ dirty NOTIFY currentChanged)
  Q_PROPERTY(QStringList tabs READ names NOTIFY tabsChanged)
  Q_PROPERTY(int current READ current NOTIFY currentChanged)
  Q_PROPERTY(int pages READ count NOTIFY currentChanged)
  Q_PROPERTY(int page READ page NOTIFY positionChanged)
  Q_PROPERTY(double scale READ scale NOTIFY positionChanged)
  Q_PROPERTY(QVariantList outline READ outline NOTIFY currentChanged)
  Q_PROPERTY(QVariantList recent READ recent NOTIFY recentChanged)
  Q_PROPERTY(int restoreCount READ restoreCount NOTIFY recentChanged)
  Q_PROPERTY(bool loading READ loading NOTIFY loadingChanged)
  Q_PROPERTY(int hits READ hits NOTIFY found)
  Q_PROPERTY(int hit READ hit NOTIFY found)
  Q_PROPERTY(QString selected READ selected NOTIFY selectionChanged)
public:
  explicit Shelf(QObject *parent = nullptr);
  ~Shelf() override;
  const Book *book() const { return active < 0 ? nullptr : &books.at(active); }
  QStringList names() const;
  int current() const { return active; }
  int count() const { return book() ? int(book()->pages.size()) : 0; }
  int page() const { return book() ? book()->page : 0; }
  double scale() const { return book() ? book()->scale : 1; }
  QVariantList outline() const;
  QVariantList recent() const;
  int restoreCount() const { return int(lastSession.size()); }
  bool loading() const { return pending > 0; }
  int hits() const { return int(matches.size()); }
  int hit() const { return matchIndex; }
  QString selected() const { return selectionText; }
  Q_INVOKABLE void open(const QUrl &url, int page = 0, double scale = 1);
  Q_INVOKABLE void restore();
  Q_INVOKABLE void cancelLoad() { ++loadVersion; }
  bool converted() const { return book() && book()->url != book()->preview; }
  bool canUndo() const { return book() && !book()->past.empty(); }
  bool canRedo() const { return book() && !book()->future.empty(); }
  bool saving() const { return writing; }
  bool dirty() const;
  Q_INVOKABLE bool unsaved(int index) const;
  Q_INVOKABLE void edit(QString action);
  Q_INVOKABLE void replaceText(QString text, int size, QColor color, bool bold);
  Q_INVOKABLE void addImage(QUrl path);
  Q_INVOKABLE void output(QUrl path, QString mode, QString range = {});
  Q_INVOKABLE void cancelOutput() { ++outputVersion; }
  void change(QList<Page> pages, int index);
  Q_INVOKABLE void activate(int index);
  Q_INVOKABLE void close(int index);
  Q_INVOKABLE void jump(int page);
  Q_INVOKABLE void zoom(double scale);
  Q_INVOKABLE void findText(QString needle);
  Q_INVOKABLE void nextMatch(int step);
  Q_INVOKABLE void copy();
  Q_INVOKABLE void clearRecent();
  Q_INVOKABLE void selectAll();
  void select(int page, QPointF start, QPointF end, bool all = false);
  void scrolled(int page);
  const QList<Match> &results() const { return matches; }
  Match selection() const { return selectedRange; }
  QImage request(const Tile &tile,
                 const std::shared_ptr<std::atomic_bool> &valid);
  qsizetype cacheBytes() const { return cache.totalCost(); }
signals:
  void preferencesChanged();
  void savingChanged();
  void exported(QUrl path);
  void tabsChanged();
  void currentChanged();
  void recentChanged();
  void positionChanged();
  void loadingChanged();
  void navigate(int page, qreal y);
  void found();
  void selectionChanged();
  void tileReady(Tile key);
  void failed(QString message);

private:
  QTemporaryDir previews;
  std::atomic_uint loadVersion = 0;
  QVariantMap preferences;
  bool writing = false;
  std::atomic_uint outputVersion = 0;
  quint64 revision = 0;
  void persist();
  void load(const QUrl &, int page, double scale, bool foreground,
            QVariantMap options);
  void resetView();
  QSettings settings;
  QVariantList lastSession;
  QUrl restoreActive;
  QTimer delay;
  QList<Book> books;
  int active = -1, pending = 0;
  quint64 nextId = 0;
  QSet<QUrl> opening;
  QThread io;
  QObject *worker;
  QHash<quint64, QPdfDocument *> documents; // worker thread only
  QCache<Tile, QImage> cache{128 * 1024 * 1024};
  QHash<Tile, std::shared_ptr<std::atomic_bool>> inFlight;
  QList<Match> matches;
  int matchIndex = -1;
  std::atomic_uint searchVersion = 0, selectVersion = 0;
  QString selectionText;
  Match selectedRange{-1, {}};
};
