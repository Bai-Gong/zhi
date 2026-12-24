#include "package.hpp"
#include <QDir>
#include <QXmlStreamReader>
#include <QtEndian>
#include <stdexcept>
#include <zlib.h>

namespace office {
namespace {
void check(bool condition) {
  if (!condition)
    throw std::runtime_error("文档包损坏、采用不支持的压缩格式或超出资源限制");
}
quint32 value(QByteArrayView data, qsizetype at, int n = 4) {
  check(at >= 0 && at + n <= data.size());
  return n == 2 ? qFromLittleEndian<quint16>(data.data() + at)
                : qFromLittleEndian<quint32>(data.data() + at);
}
quint32 checksum(const QByteArray &data) {
  return quint32(crc32(0, reinterpret_cast<const Bytef *>(data.constData()),
                       uInt(data.size())));
}
void put(QByteArray &out, quint32 v, int n = 4) {
  auto le = qToLittleEndian(v);
  out.append(reinterpret_cast<const char *>(&le), n);
}
} // namespace
Package::Package(QByteArray data) : bytes(std::move(data)) {
  check(bytes.size() <= 64 * 1024 * 1024 && bytes.size() >= 22);
  auto end = bytes.size() - 22;
  while (end >= 0 && end >= bytes.size() - 65557) {
    if (value(bytes, end) == 0x06054b50 &&
        end + 22 + value(bytes, end + 20, 2) == bytes.size())
      break;
    --end;
  }
  check(end >= 0 && end >= bytes.size() - 65557 && !value(bytes, end + 4));
  auto count = value(bytes, end + 10, 2);
  qsizetype at = value(bytes, end + 16);
  auto stop = at + value(bytes, end + 12);
  check(count > 0 && count <= 10000 && stop <= end &&
        value(bytes, end + 8, 2) == count);
  quint64 total = 0;
  for (unsigned i = 0; i < count; ++i) {
    check(at + 46 <= stop && value(bytes, at) == 0x02014b50);
    auto flags = value(bytes, at + 8, 2), method = value(bytes, at + 10, 2);
    auto packed = value(bytes, at + 20), length = value(bytes, at + 24);
    auto nameSize = value(bytes, at + 28, 2);
    qsizetype local = value(bytes, at + 42);
    auto next = at + 46 + nameSize + value(bytes, at + 30, 2) +
                value(bytes, at + 32, 2);
    total += length;
    check(next <= stop && !(flags & 1) && (method == 0 || method == 8) &&
          value(bytes, at + 34, 2) == 0 && length <= 64 * 1024 * 1024 &&
          total <= 256 * 1024 * 1024 && value(bytes, local) == 0x04034b50);
    check(value(bytes, local + 8, 2) == method &&
          value(bytes, local + 6, 2) == flags &&
          value(bytes, local + 26, 2) == nameSize);
    auto pos = local + 30 + nameSize + value(bytes, local + 28, 2);
    check(pos + packed <= value(bytes, end + 16));
    auto name = bytes.mid(at + 46, nameSize);
    auto key = QString::fromUtf8(name);
    check(!key.isEmpty() && !entries.contains(key) && !key.startsWith('/') &&
          !key.contains('\\') && !key.contains("../") &&
          !key.contains(QChar::Null) &&
          bytes.mid(local + 30, nameSize) == name);
    entries.insert(key, Entry{int(pos), int(packed), int(length),
                              value(bytes, at + 16), method == 8});
    at = next;
  }
  check(at == stop && contains("[Content_Types].xml"));
}
QByteArray Package::read(QString path) const {
  check(entries.contains(path));
  auto e = entries.value(path);
  QByteArray result;
  if (!e.deflated) {
    check(e.packed == e.length);
    result = bytes.mid(e.pos, e.length);
  } else {
    result.resize(e.length + 1);
    z_stream stream{};
    stream.next_in = reinterpret_cast<Bytef *>(
        const_cast<char *>(bytes.constData() + e.pos));
    stream.avail_in = uInt(e.packed);
    stream.next_out = reinterpret_cast<Bytef *>(result.data());
    stream.avail_out = uInt(result.size());
    check(inflateInit2(&stream, -MAX_WBITS) == Z_OK);
    int rc = inflate(&stream, Z_FINISH);
    inflateEnd(&stream);
    check(rc == Z_STREAM_END && stream.total_out == uLong(e.length) &&
          stream.total_in == uLong(e.packed));
    result.resize(e.length);
  }
  check(checksum(result) == e.checksum);
  return result;
}
QDomElement Package::xml(QString path) const {
  auto data = read(path);
  QXmlStreamReader xml(data);
  int depth = 0, nodes = 0;
  while (!xml.atEnd()) {
    auto t = xml.readNext();
    check(t != QXmlStreamReader::DTD && t != QXmlStreamReader::EntityReference);
    if (t == QXmlStreamReader::StartElement) {
      check(++depth <= 96 && ++nodes <= 500000);
    }
    if (t == QXmlStreamReader::EndElement)
      --depth;
  }
  check(!xml.hasError());
  QDomDocument doc;
  check(bool(
      doc.setContent(data, QDomDocument::ParseOption::UseNamespaceProcessing)));
  return doc.documentElement();
}
QHash<QString, QString> Package::relations(QString part) const {
  auto slash = part.lastIndexOf('/');
  auto base = part.left(slash + 1);
  auto path = base + "_rels/" + part.mid(slash + 1) + ".rels";
  QHash<QString, QString> out;
  if (!contains(path))
    return out;
  auto root = xml(path);
  for (auto r = root.firstChildElement(); !r.isNull();
       r = r.nextSiblingElement()) {
    auto target = r.attribute("Target");
    if (r.attribute("TargetMode") == "External" || target.contains(':') ||
        target.contains('\\'))
      continue;
    target =
        QDir::cleanPath(target.startsWith('/') ? target.mid(1) : base + target);
    if (contains(target))
      out.insert(r.attribute("Id"), target);
  }
  return out;
}
QByteArray store(const QMap<QString, QByteArray> &files) {
  check(files.size() <= 10000);
  QByteArray out, central;
  for (auto it = files.cbegin(); it != files.cend(); ++it) {
    auto name = it.key().toUtf8();
    const auto &payload = it.value();
    check(name.size() <= 65535 &&
          out.size() + payload.size() <= 64 * 1024 * 1024);
    QByteArray fields;
    put(fields, 20, 2);
    put(fields, 0x800, 2);
    put(fields, 0, 2);
    put(fields, 0, 2);
    put(fields, 33, 2);
    put(fields, checksum(payload));
    put(fields, quint32(payload.size()));
    put(fields, quint32(payload.size()));
    put(fields, quint32(name.size()), 2);
    put(fields, 0, 2);
    put(central, 0x02014b50);
    put(central, 20, 2);
    central += fields;
    central += QByteArray(10, 0);
    put(central, quint32(out.size()));
    central += name;
    put(out, 0x04034b50);
    out += fields;
    out += name;
    out += payload;
  }
  auto offset = quint32(out.size());
  out += central;
  put(out, 0x06054b50);
  put(out, 0);
  put(out, quint32(files.size()), 2);
  put(out, quint32(files.size()), 2);
  put(out, quint32(central.size()));
  put(out, offset);
  put(out, 0, 2);
  return out;
}
} // namespace office
