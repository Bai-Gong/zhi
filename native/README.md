# 百工·纸原生预览

需要 CMake 3.24+、C++20、Qt 6.10（Quick、QuickControls2、Pdf、Test）及已安装的 Fang 0.1.0。把 Qt 平台目录和坊安装前缀加入 CMAKE_PREFIX_PATH。

```sh
cmake -S native -B build-native -DCMAKE_BUILD_TYPE=Release
cmake --build build-native
ctest --test-dir build-native --output-on-failure
cmake --install build-native --prefix "$HOME/BaiGongPreview"
```

通过菜单、拖放或命令行打开本地 PDF。支持多标签、目录、缩略图、文本查找和复制、页码、25% 到 400% 缩放及会话恢复。中键拖动平移。每份文件的状态单独记录，原生版与 Tauri 版设置隔离。

后台线程串行使用 QPdfDocument，视口按 768 像素分块请求，图块缓存上限 128 MiB（不包括渲染引擎、当前绘制和 GPU 占用）。同时最多 32 个标签，单份最多 5 万页。搜索每页最多 1000 处，累计达到 1 万处后停止扫描下一页。受保护文档暂不支持。

测试在临时目录生成 PDF，检查分块区域、搜索、旋转坐标、千页文档、原件字节、会话、异常文件和连续切换。旧版仍保留供对照与回退。
