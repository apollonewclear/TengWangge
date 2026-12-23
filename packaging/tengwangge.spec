Name:           tengwangge
Version:        2.1.0
Release:        1%{?dist}
Summary:        滕王阁（TengWangge）可扩展桌面工具箱平台

License:        Proprietary
URL:            https://github.com/apollonewclear/TengWangge
Source0:        %{name}-%{version}.tar.gz

BuildRequires:  gcc-c++ >= 10
BuildRequires:  cmake >= 3.16
BuildRequires:  make
BuildRequires:  qt5-qtbase-devel >= 5.15

Requires:       qt5-qtbase >= 5.15
Requires:       qt5-qtbase-gui >= 5.15

%description
面向麒麟 KylinSec / openEuler 桌面的“外壳 + 多工具模块”可扩展运维工具箱平台（v2.1），
集成 QSourceHighliter 多语言语法高亮引擎，提供 Obsidian Aurora / Frosted Daylight 双科技主题、左右双栏分屏与 8 大内置运维工具。

%prep
%autosetup -n %{name}-%{version}

%build
cmake -S . -B build \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX=%{_prefix} \
    -DTENGWANGGE_PREFER_SYSTEM_QT=ON \
    -DTENGWANGGE_WARNINGS_AS_ERRORS=ON \
    -DTENGWANGGE_BUILD_TESTS=ON
cmake --build build -j"$(nproc)"

%check
QT_QPA_PLATFORM=offscreen ctest --test-dir build --output-on-failure

%install
DESTDIR=%{buildroot} cmake --install build

%files
%{_bindir}/TengWangge
%{_datadir}/applications/TengWangge.desktop
%{_datadir}/icons/hicolor/scalable/apps/tengwangge.svg
%doc %{_docdir}/TengWangge/README.md

%changelog
* Wed Dec 23 2026 TengWangge Team <dev@example.com> - 2.1.0-1
- TengWangge 2.1.0 KylinSec OS 3.5 verified release package (8 core operational modules)
