#pragma once
#include <QByteArray>
#include <QDomDocument>
#include <QHash>
#include <QMap>
#include <QString>
namespace office {
// Office packages are read in memory only. No entry is ever expanded to a path.
class Package {
  struct Entry {
    int pos, packed, length;
    unsigned checksum;
    bool deflated;
  };
  QByteArray bytes;
  QHash<QString, Entry> entries;

public:
  explicit Package(QByteArray data);
  bool contains(QString path) const { return entries.contains(path); }
  QByteArray read(QString path) const;
  QDomElement xml(QString path) const;
  QHash<QString, QString> relations(QString part) const;
};
QByteArray store(const QMap<QString, QByteArray> &files);
} // namespace office
