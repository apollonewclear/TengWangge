#pragma once

#include <QProcessEnvironment>

namespace tw {

// 为调用宿主机原生命令（bash / python3 / gdb / tar / disql / ksql 等）构造干净的子进程环境：
// 当程序由自包含便携包（TengWangge.sh）启动时，自动剥离便携包注入的 LD_LIBRARY_PATH 与
// QT_PLUGIN_PATH，恢复宿主机原始环境变量，避免打包的 OpenSSL/GLib/Kerberos 共享库污染外部命令。
QProcessEnvironment cleanHostProcessEnvironment();

} // namespace tw
