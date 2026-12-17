# ETS 2 (1.62.4.2s) Pencere Yayını Plugini

`Baldywaldy09/PrismTextureStreamer` mimarisi temel alınarak **Euro Truck Simulator 2 (1.62.4.2s)** için derlenmeye hazır güncellenmiş sürümdür.

## 1.62.4.2s Doğrulanan Özellikler
- `eurotrucks2.exe` (1.62.4.2s) üzerinde `memserver_texture_queue_processor` (`0x170` / `0x180` kuyruk ofsetleri), `gps_render_check`, `dashboard_render_check` ve `custom_screen_render_check` (`74 78` kısa atlama yaması) imzaları doğrulanmıştır.
- Harici video çözücü çıkarılarak hafif ve kararlı **Pencere Yakalama (`WindowSource`)** akışına odaklanılmıştır.

## Kurulum
1. GitHub Actions çıktısından (`PrismMultimediaPlugin-win64`) çıkan `PrismMultimediaPlugin.dll` ve `patterns.ini` dosyalarını `<ETS2 Klasörü>\bin\win_x64\plugins\` içine kopyalayın.
2. Oyunu DirectX 11 modunda başlatın ve **Ctrl + F8** ile menüyü açın.

## Diğer kamyonlarda çalışmama sorunu (yol keşfi)
Plugin, ekran dokusunu yalnızca `.tobj` yolu **birebir eşleşince** yönlendirir (varsayılan: `/vehicle/truck/share/gps.tobj`).
Farklı kamyonlar farklı yol kullanıyorsa yönlendirme 0 kalır.
- Menüdeki **Yol Kesfi** bölümü veya `tobj_paths.log` ile o kamyonun yolunu bulun, **GPS'e ekle / Dash'e ekle** deyin, ardından **Apply**.
- "Orijinal .tobj" alanında birden fazla yol `|` ile ayrılır, `*` joker karakter desteklenir (örn. `/vehicle/truck/*/gps.tobj`).
