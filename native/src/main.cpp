#include "view.hpp"
#include <fang/application.hpp>
int main(int argc, char **argv) {
  fang::Application app(argc, argv, QStringLiteral("百工·纸"));
  qmlRegisterType<PaperView>("Baigong.Paper", 1, 0, "PaperView");
  Shelf shelf;
  return app.run(shelf);
}
