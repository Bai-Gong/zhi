#pragma once
#include <QPdfDocument>
#include <QUrl>
#include <QVariantMap>
#include <functional>
namespace office {
using Check = std::function<void()>;
void convert(QUrl from, QString target, QVariantMap options,
             const Check &cancel);
QList<QStringList> csv(QByteArray data, bool gb18030);
QByteArray word(QPdfDocument &pdf, const QList<int> &order,
                const Check &cancel);
} // namespace office
