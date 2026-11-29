Name:           spline
Version:        0.1.0
Release:        1%{?dist}
Summary:        Clean GNOME SVG vector editor built with GTK 4 and Libadwaita

License:        MIT
URL:            https://github.com/Spondle/Spline
Source0:        %{url}/archive/v%{version}/Spline-%{version}.tar.gz

BuildRequires:  appstream
BuildRequires:  desktop-file-utils
BuildRequires:  gcc
BuildRequires:  meson
BuildRequires:  pkgconfig(cairo)
BuildRequires:  pkgconfig(gtk4) >= 4.12
BuildRequires:  pkgconfig(libadwaita-1) >= 1.6
BuildRequires:  pkgconfig(libxml-2.0)
BuildRequires:  pkgconfig(pangocairo)

Requires:       hicolor-icon-theme

%description
Spline is a fast, GNOME-native SVG vector graphics editor written in C
with GTK 4, Libadwaita, Cairo, PangoCairo, and libxml2.

%prep
%autosetup -n Spline-%{version}

%build
%meson
%meson_build

%install
%meson_install

%check
%meson_test
desktop-file-validate %{buildroot}%{_datadir}/applications/io.github.spondle.Spline.desktop
appstreamcli validate --no-net %{buildroot}%{_datadir}/metainfo/io.github.spondle.Spline.metainfo.xml

%files
%license LICENSE
%doc README.md CHANGELOG.md
%{_bindir}/spline
%{_datadir}/applications/io.github.spondle.Spline.desktop
%{_datadir}/metainfo/io.github.spondle.Spline.metainfo.xml
%{_datadir}/icons/hicolor/scalable/apps/io.github.spondle.Spline.svg
%{_datadir}/icons/hicolor/symbolic/apps/io.github.spondle.Spline-symbolic.svg

%changelog
* Sun Nov 29 2026 spondle <noreply@example.invalid> - 0.1.0-1
- Initial release
