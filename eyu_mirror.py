"""
EyudiOS — EyuMirror Profesyonel Masaüstü İstemcisi
USB Seri Port (PySerial) ve Yüksek Hızlı Wi-Fi TCP Destekli, Düşük Gecikmeli, 
Satır-Doğrulamalı (CRC) Ekran Aktarımı ve Çift Yönlü Giriş Kontrolcüsü (Klavye & Fare).
"""

import sys
import time
import socket
import serial
import serial.tools.list_ports
from PyQt5.QtCore import Qt, QThread, pyqtSignal, QPoint, QSettings
from PyQt5.QtGui import QImage, QPixmap, QPainter, QColor, QFont
from PyQt5.QtWidgets import (
    QApplication, QMainWindow, QWidget, QVBoxLayout, QHBoxLayout,
    QComboBox, QPushButton, QLabel, QStatusBar, QMessageBox, QCheckBox,
    QLineEdit, QStackedWidget, QGroupBox
)

WIDTH = 400
HEIGHT = 300

# 256 Renk Palet Tabloları
def build_palette(mode='8bit'):
    table = []
    for i in range(256):
        if mode == '3bit':
            # 3-Bit VGA: Bit 2=R, Bit 5=G, Bit 7=B
            r = 255 if ((i & 0x04) or (i & 0x07) >= 3) else 0
            g = 255 if ((i & 0x20) or ((i >> 3) & 0x07) >= 3) else 0
            b = 255 if ((i & 0x80) or ((i >> 6) & 0x03) >= 1) else 0
        else:
            # 8-Bit Bitluni VGA: R:0..2, G:3..5, B:6..7
            r = round((i & 0x07) * (255 / 7))
            g = round(((i >> 3) & 0x07) * (255 / 7))
            b = round(((i >> 6) & 0x03) * (255 / 3))
        table.append((r, g, b))
    return table

PALETTE_8BIT = build_palette('8bit')
PALETTE_3BIT = build_palette('3bit')

# Qt Key -> (HID Usage Code, ASCII)
KEY_MAP = {
    Qt.Key_Return: (0x28, 13),
    Qt.Key_Enter: (0x28, 13),
    Qt.Key_Escape: (0x29, 27),
    Qt.Key_Backspace: (0x2A, 8),
    Qt.Key_Tab: (0x2B, 9),
    Qt.Key_Space: (0x2C, 32),
    Qt.Key_Right: (0x4F, 0),
    Qt.Key_Left: (0x50, 0),
    Qt.Key_Down: (0x51, 0),
    Qt.Key_Up: (0x52, 0),
    Qt.Key_F1: (0x3A, 0),
    Qt.Key_F2: (0x3B, 0),
    Qt.Key_F3: (0x3C, 0),
    Qt.Key_F4: (0x3D, 0),
    Qt.Key_F5: (0x3E, 0),
    Qt.Key_F6: (0x3F, 0),
    Qt.Key_F7: (0x40, 0),
    Qt.Key_F8: (0x41, 0),
    Qt.Key_F9: (0x42, 0),
    Qt.Key_F10: (0x43, 0),
    Qt.Key_F11: (0x44, 0),
    Qt.Key_F12: (0x45, 0),
    Qt.Key_Insert: (0x49, 0),
    Qt.Key_Home: (0x4A, 0),
    Qt.Key_PageUp: (0x4B, 0),
    Qt.Key_Delete: (0x4C, 127),
    Qt.Key_End: (0x4D, 0),
    Qt.Key_PageDown: (0x4E, 0),
}

def get_key_hid_ascii(event):
    key = event.key()
    text = event.text()
    modifiers = event.modifiers()

    mod = 0
    if modifiers & Qt.ShiftModifier:
        mod |= 0x02
    if modifiers & Qt.ControlModifier:
        mod |= 0x01
    if modifiers & Qt.AltModifier:
        mod |= 0x04
    if modifiers & Qt.MetaModifier:
        mod |= 0x08

    if key in KEY_MAP:
        hid, ascii_code = KEY_MAP[key]
        return mod, hid, ascii_code

    if Qt.Key_A <= key <= Qt.Key_Z:
        hid = 0x04 + (key - Qt.Key_A)
        ascii_code = ord(text) if text else (ord('A') + (key - Qt.Key_A) if (mod & 2) else ord('a') + (key - Qt.Key_A))
        return mod, hid, ascii_code

    if Qt.Key_1 <= key <= Qt.Key_9:
        hid = 0x1E + (key - Qt.Key_1)
        ascii_code = ord(text) if text else ord('1') + (key - Qt.Key_1)
        return mod, hid, ascii_code

    if key == Qt.Key_0:
        hid = 0x27
        ascii_code = ord(text) if text else ord('0')
        return mod, hid, ascii_code

    if text and len(text) == 1:
        code = ord(text[0])
        if 32 <= code <= 126:
            return mod, 0, code

    return None


class BaseMirrorWorker(QThread):
    frame_ready = pyqtSignal(QImage, int)
    status_updated = pyqtSignal(str, bool)
    stats_updated = pyqtSignal(float, float) # fps, kbps

    def __init__(self, color_mode='8bit'):
        super().__init__()
        self.color_mode = color_mode
        self.running = True
        self.palette = PALETTE_3BIT if color_mode == '3bit' else PALETTE_8BIT

    def set_color_mode(self, mode):
        self.color_mode = mode
        self.palette = PALETTE_3BIT if mode == '3bit' else PALETTE_8BIT

    def send_command(self, cmd):
        pass

    def stop(self):
        self.running = False
        self.wait(1000)

    def parse_stream(self, read_func):
        buf = bytearray()
        pixels = bytearray(WIDTH * HEIGHT * 3) # RGB888
        raw_pixels = bytearray(WIDTH * HEIGHT)

        frame_count = 0
        byte_count = 0
        last_stat_time = time.time()

        while self.running:
            try:
                chunk = read_func()
                if not chunk:
                    continue
                buf.extend(chunk)
                byte_count += len(chunk)

                # Tampon aşırı büyürse eskiyi temizle
                if len(buf) > 131072:
                    last_hdr = buf.rfind(b"\x55\xAA\x4D\x52")
                    if last_hdr != -1:
                        buf = buf[last_hdr:]
                    else:
                        buf.clear()
                        continue

                # Paketleri tara
                while True:
                    hdr_idx = buf.find(b"\x55\xAA\x4D\x52")
                    if hdr_idx == -1:
                        if len(buf) > 3:
                            buf = buf[-3:]
                        break
                    
                    if hdr_idx > 0:
                        buf = buf[hdr_idx:]

                    # Header (10B): [55 AA 4D 52] + id(2B) + w(2B) + h(2B)
                    if len(buf) < 10:
                        break

                    w = buf[6] | (buf[7] << 8)
                    h = buf[8] | (buf[9] << 8)
                    if w != WIDTH or h != HEIGHT:
                        buf = buf[4:]
                        continue

                    # Footer'ın (0x4D 0x52 0xAA 0x55) gelip gelmediğini kontrol et
                    footer_idx = buf.find(b"\x4D\x52\xAA\x55", 10)
                    if footer_idx == -1:
                        # Henüz footer gelmedi. Eğer arkadan yeni bir header geldiyse (footer kaybolduysa)
                        next_hdr = buf.find(b"\x55\xAA\x4D\x52", 10)
                        if next_hdr != -1:
                            buf = buf[next_hdr:]
                            continue
                        break

                    # Tam kare mevcut (10 ile footer_idx arası)
                    frame_data = buf[10:footer_idx]
                    ptr = 0
                    frame_len = len(frame_data)
                    lines_decoded = 0

                    while ptr + 7 <= frame_len:
                        # Line Sync Marker: 0xAA, 0x55
                        if frame_data[ptr] != 0xAA or frame_data[ptr+1] != 0x55:
                            next_sync = frame_data.find(b"\xAA\x55", ptr + 1)
                            if next_sync != -1:
                                ptr = next_sync
                                continue
                            else:
                                break

                        line_y = frame_data[ptr+2] | (frame_data[ptr+3] << 8)
                        rle_len = frame_data[ptr+4] | (frame_data[ptr+5] << 8)

                        if line_y >= HEIGHT or rle_len > 850 or (ptr + 6 + rle_len + 1 > frame_len):
                            ptr += 2
                            continue

                        # Checksum doğrula
                        calc_chk = (line_y & 0xFF) ^ ((line_y >> 8) & 0xFF) ^ (rle_len & 0xFF) ^ ((rle_len >> 8) & 0xFF)
                        line_rle = frame_data[ptr+6 : ptr+6+rle_len]
                        for b in line_rle:
                            calc_chk ^= b
                        
                        pkt_chk = frame_data[ptr + 6 + rle_len]
                        if calc_chk == pkt_chk:
                            line_start = line_y * WIDTH
                            px = 0
                            pal = self.palette
                            for r in range(0, rle_len, 2):
                                cnt = line_rle[r]
                                col_idx = line_rle[r+1] if (r + 1 < rle_len) else 0
                                rgb = pal[col_idx]
                                for _ in range(cnt):
                                    if px < WIDTH:
                                        p_idx = line_start + px
                                        raw_pixels[p_idx] = col_idx
                                        rgb_idx = p_idx * 3
                                        pixels[rgb_idx] = rgb[0]
                                        pixels[rgb_idx+1] = rgb[1]
                                        pixels[rgb_idx+2] = rgb[2]
                                        px += 1
                            lines_decoded += 1

                        ptr += 6 + rle_len + 1

                    # Kareyi ekrana gönder
                    img = QImage(bytes(pixels), WIDTH, HEIGHT, WIDTH * 3, QImage.Format_RGB888).copy()
                    self.frame_ready.emit(img, lines_decoded)
                    frame_count += 1
                    buf = buf[footer_idx + 4:]

                    # İstatistikler (FPS ve Bant Genişliği)
                    now = time.time()
                    elapsed = now - last_stat_time
                    if elapsed >= 1.0:
                        fps = frame_count / elapsed
                        kbps = (byte_count / 1024.0) / elapsed
                        self.stats_updated.emit(fps, kbps)
                        frame_count = 0
                        byte_count = 0
                        last_stat_time = now

            except Exception:
                pass


class SerialWorker(BaseMirrorWorker):
    def __init__(self, port_name, baud=2000000, color_mode='8bit'):
        super().__init__(color_mode)
        self.port_name = port_name
        self.baud = baud
        self.ser = None

    def send_command(self, cmd):
        if self.ser and self.ser.is_open:
            try:
                msg = (cmd + "\n").encode('utf-8')
                self.ser.write(msg)
                self.ser.flush()
            except Exception:
                pass

    def run(self):
        try:
            self.ser = serial.Serial(self.port_name, self.baud, timeout=0.1)
            self.status_updated.emit(f"USB Seri Bağlandı: {self.port_name} ({self.baud} Baud)", True)
            self.send_command("mirror on")
        except Exception as e:
            self.status_updated.emit(f"Port açılamadı: {e}", False)
            return

        def read_chunk():
            return self.ser.read(4096)

        self.parse_stream(read_chunk)

        if self.ser and self.ser.is_open:
            try:
                self.ser.write(b"mirror off\n")
                self.ser.close()
            except Exception:
                pass
        self.status_updated.emit("Seri bağlantı kesildi.", False)


class TcpWorker(BaseMirrorWorker):
    def __init__(self, host, port=8092, color_mode='8bit'):
        super().__init__(color_mode)
        self.host = host
        self.port = port
        self.sock = None

    def send_command(self, cmd):
        if self.sock:
            try:
                msg = (cmd + "\n").encode('utf-8')
                self.sock.sendall(msg)
            except Exception:
                pass

    def run(self):
        try:
            self.status_updated.emit(f"TCP Bağlanıyor: {self.host}:{self.port} ...", False)
            self.sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
            self.sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
            self.sock.settimeout(3.0)
            self.sock.connect((self.host, self.port))
            self.status_updated.emit(f"Wi-Fi TCP Bağlandı: {self.host}:{self.port}", True)
            self.send_command("mirror on")
        except Exception as e:
            self.status_updated.emit(f"TCP Bağlantı Hatası: {e}", False)
            if self.sock:
                try:
                    self.sock.close()
                except Exception:
                    pass
                self.sock = None
            return

        def read_chunk():
            try:
                data = self.sock.recv(8192)
                if not data:
                    self.running = False
                    return None
                return data
            except socket.timeout:
                return None
            except Exception:
                self.running = False
                return None

        self.parse_stream(read_chunk)

        if self.sock:
            try:
                self.sock.sendall(b"mirror off\n")
                self.sock.close()
            except Exception:
                pass
            self.sock = None
        self.status_updated.emit("Wi-Fi TCP bağlantısı kesildi.", False)


class ScreenWidget(QWidget):
    def __init__(self, main_win, parent=None):
        super().__init__(parent)
        self.main_win = main_win
        self.current_frame = None
        self.setMouseTracking(True)
        self.setFocusPolicy(Qt.StrongFocus)
        self.setStyleSheet("background-color: #000000; border: 2px solid #1f293d; border-radius: 8px;")

    def set_frame(self, img):
        self.current_frame = img
        self.update()

    def get_esp_coords(self, pos):
        w = self.width()
        h = self.height()
        scale = min(w / WIDTH, h / HEIGHT)
        target_w = int(WIDTH * scale)
        target_h = int(HEIGHT * scale)
        x_off = (w - target_w) // 2
        y_off = (h - target_h) // 2

        px = pos.x() - x_off
        py = pos.y() - y_off

        if px < 0 or py < 0 or px >= target_w or py >= target_h:
            return None, None

        esp_x = int(px / scale)
        esp_y = int(py / scale)
        esp_x = max(0, min(WIDTH - 1, esp_x))
        esp_y = max(0, min(HEIGHT - 1, esp_y))
        return esp_x, esp_y

    def keyPressEvent(self, event):
        if self.main_win.enable_keyboard and self.main_win.worker:
            res = get_key_hid_ascii(event)
            if res:
                mod, hid, ascii_code = res
                cmd = f"KD,{mod:x},{hid:x},{ascii_code}"
                self.main_win.worker.send_command(cmd)
                event.accept()
                return
        super().keyPressEvent(event)

    def keyReleaseEvent(self, event):
        if self.main_win.enable_keyboard and self.main_win.worker:
            res = get_key_hid_ascii(event)
            if res:
                mod, hid, ascii_code = res
                cmd = f"KU,{mod:x},{hid:x},{ascii_code}"
                self.main_win.worker.send_command(cmd)
                event.accept()
                return
        super().keyReleaseEvent(event)

    def mouseMoveEvent(self, event):
        if self.main_win.enable_mouse and self.main_win.worker:
            x, y = self.get_esp_coords(event.pos())
            if x is not None and y is not None:
                self.main_win.worker.send_command(f"MA,{x},{y}")
        super().mouseMoveEvent(event)

    def mousePressEvent(self, event):
        self.setFocus()
        if self.main_win.enable_mouse and self.main_win.worker:
            x, y = self.get_esp_coords(event.pos())
            if x is not None and y is not None:
                self.main_win.worker.send_command(f"MA,{x},{y}")
            btn_code = 1 if event.button() == Qt.LeftButton else (2 if event.button() == Qt.RightButton else 4)
            self.main_win.worker.send_command(f"MB,{btn_code},1")
        super().mousePressEvent(event)

    def mouseReleaseEvent(self, event):
        if self.main_win.enable_mouse and self.main_win.worker:
            btn_code = 1 if event.button() == Qt.LeftButton else (2 if event.button() == Qt.RightButton else 4)
            self.main_win.worker.send_command(f"MB,{btn_code},0")
        super().mouseReleaseEvent(event)

    def wheelEvent(self, event):
        if self.main_win.enable_mouse and self.main_win.worker:
            delta = event.angleDelta().y() // 120 # 1 notch = +/- 1
            if delta != 0:
                self.main_win.worker.send_command(f"MW,{delta}")
                event.accept()
                return
        super().wheelEvent(event)

    def paintEvent(self, event):
        painter = QPainter(self)
        painter.setRenderHint(QPainter.SmoothPixmapTransform, False)
        if self.current_frame:
            w = self.width()
            h = self.height()
            scale = min(w / WIDTH, h / HEIGHT)
            target_w = int(WIDTH * scale)
            target_h = int(HEIGHT * scale)
            x_off = (w - target_w) // 2
            y_off = (h - target_h) // 2
            painter.drawImage(x_off, y_off, self.current_frame.scaled(target_w, target_h, Qt.IgnoreAspectRatio, Qt.FastTransformation))
        else:
            painter.setPen(QColor(100, 100, 100))
            painter.setFont(QFont("Consolas", 12))
            painter.drawText(self.rect(), Qt.AlignCenter, "ESP32'ye Bağlanın (USB Seri veya Wi-Fi TCP)")


class MainWindow(QMainWindow):
    def __init__(self):
        super().__init__()
        self.setWindowTitle("EyudiOS S3 — EyuMirror Desktop")
        self.resize(920, 750)
        self.setStyleSheet("background-color: #0f172a; color: #f8fafc;")

        self.settings = QSettings("Eyudio", "EyuMirror")
        self.worker = None
        self.enable_keyboard = True
        self.enable_mouse = False
        self.init_ui()

    def init_ui(self):
        central = QWidget()
        self.setCentralWidget(central)
        layout = QVBoxLayout(central)

        # Üst Kontrol Çubuğu (Satır 1: Bağlantı Modu & Bağlantı Parametreleri)
        top_bar = QHBoxLayout()

        top_bar.addWidget(QLabel("Mod:"))
        self.conn_type_combo = QComboBox()
        self.conn_type_combo.setStyleSheet("background: #1e293b; color: white; padding: 6px; border-radius: 4px; font-weight: bold;")
        self.conn_type_combo.addItems(["🌐 Wi-Fi (TCP)", "🔌 USB Seri Port"])
        self.conn_type_combo.currentIndexChanged.connect(self.on_conn_type_changed)
        top_bar.addWidget(self.conn_type_combo)

        # Parametre Stack Widget (TCP parametreleri veya Seri Port parametreleri)
        self.param_stack = QStackedWidget()

        # Sayfa 0: TCP
        tcp_widget = QWidget()
        tcp_layout = QHBoxLayout(tcp_widget)
        tcp_layout.setContentsMargins(0, 0, 0, 0)
        tcp_layout.addWidget(QLabel("IP:"))
        self.ip_edit = QLineEdit(self.settings.value("last_ip", "192.168.1.50"))
        self.ip_edit.setPlaceholderText("ESP32 IP Adresi")
        self.ip_edit.setStyleSheet("background: #1e293b; color: white; padding: 6px; border-radius: 4px; max-width: 130px;")
        tcp_layout.addWidget(self.ip_edit)
        tcp_layout.addWidget(QLabel("Port:"))
        self.port_edit = QLineEdit(self.settings.value("last_port", "8092"))
        self.port_edit.setStyleSheet("background: #1e293b; color: white; padding: 6px; border-radius: 4px; max-width: 65px;")
        tcp_layout.addWidget(self.port_edit)
        self.param_stack.addWidget(tcp_widget)

        # Sayfa 1: USB Seri
        serial_widget = QWidget()
        serial_layout = QHBoxLayout(serial_widget)
        serial_layout.setContentsMargins(0, 0, 0, 0)
        self.port_combo = QComboBox()
        self.port_combo.setStyleSheet("background: #1e293b; color: white; padding: 6px; border-radius: 4px; min-width: 140px;")
        self.refresh_ports()
        serial_layout.addWidget(QLabel("Port:"))
        serial_layout.addWidget(self.port_combo)

        self.refresh_btn = QPushButton("🔄")
        self.refresh_btn.setToolTip("Portları Yenile")
        self.refresh_btn.setStyleSheet("background: #334155; color: white; padding: 6px 10px; border-radius: 4px;")
        self.refresh_btn.clicked.connect(self.refresh_ports)
        serial_layout.addWidget(self.refresh_btn)

        self.baud_combo = QComboBox()
        self.baud_combo.setStyleSheet("background: #1e293b; color: white; padding: 6px; border-radius: 4px;")
        self.baud_combo.addItems(["2000000", "921600", "115200"])
        serial_layout.addWidget(QLabel("Baud:"))
        serial_layout.addWidget(self.baud_combo)
        self.param_stack.addWidget(serial_widget)

        top_bar.addWidget(self.param_stack)

        # Palet Seçimi
        top_bar.addWidget(QLabel("Palet:"))
        self.mode_combo = QComboBox()
        self.mode_combo.setStyleSheet("background: #1e293b; color: white; padding: 6px; border-radius: 4px;")
        self.mode_combo.addItems(["🎨 8-Bit VGA", "📺 3-Bit VGA"])
        self.mode_combo.currentIndexChanged.connect(self.on_mode_changed)
        top_bar.addWidget(self.mode_combo)

        # Bağlan Butonu
        self.connect_btn = QPushButton("🚀 Bağlan")
        self.connect_btn.setStyleSheet("background: #0284c7; color: white; font-weight: bold; padding: 6px 16px; border-radius: 4px;")
        self.connect_btn.clicked.connect(self.toggle_connection)
        top_bar.addWidget(self.connect_btn)

        layout.addLayout(top_bar)

        # Kontrol Ayarları Çubuğu (Satır 2: Klavye / Fare Toggles & Hızlı Butonlar)
        control_bar = QHBoxLayout()
        control_bar.setContentsMargins(4, 0, 4, 4)

        self.kb_check = QCheckBox("⌨️ Klavye Kontrolü (Aktif)")
        self.kb_check.setChecked(True)
        self.kb_check.setStyleSheet("color: #38bdf8; font-weight: bold;")
        self.kb_check.toggled.connect(self.on_kb_toggled)
        control_bar.addWidget(self.kb_check)

        self.mouse_check = QCheckBox("🖱️ Fare Kontrolü (Tıklama, Konum & Tekerlek)")
        self.mouse_check.setChecked(False)
        self.mouse_check.setStyleSheet("color: #94a3b8;")
        self.mouse_check.toggled.connect(self.on_mouse_toggled)
        control_bar.addWidget(self.mouse_check)

        control_bar.addStretch()

        self.mirror_on_btn = QPushButton("📤 mirror on")
        self.mirror_on_btn.setStyleSheet("background: #10b981; color: white; padding: 4px 10px; border-radius: 4px; font-size: 11px;")
        self.mirror_on_btn.clicked.connect(lambda: self.worker.send_command("mirror on") if self.worker else None)
        control_bar.addWidget(self.mirror_on_btn)

        help_lbl = QLabel("💡 Ekrana tıklayarak klavye ve fare odağını aktif edebilirsiniz.")
        help_lbl.setStyleSheet("color: #64748b; font-size: 11px;")
        control_bar.addWidget(help_lbl)

        layout.addLayout(control_bar)

        # Ekran Alanı
        self.screen = ScreenWidget(self)
        layout.addWidget(self.screen, 1)

        # Durum Çubuğu
        self.status = QStatusBar()
        self.setStatusBar(self.status)
        self.status_lbl = QLabel("Hazır. Wi-Fi IP veya COM Port seçip Bağlan butonuna basın.")
        self.fps_lbl = QLabel("FPS: -- | Hız: -- KB/s")
        self.fps_lbl.setStyleSheet("color: #38bdf8; font-weight: bold; margin-right: 8px;")
        self.status.addWidget(self.status_lbl, 1)
        self.status.addPermanentWidget(self.fps_lbl)

        # Kayıtlı modu yükle
        saved_mode = self.settings.value("last_mode", 0, type=int)
        self.conn_type_combo.setCurrentIndex(saved_mode)
        self.on_conn_type_changed(saved_mode)

    def on_conn_type_changed(self, idx):
        self.param_stack.setCurrentIndex(idx)
        self.settings.setValue("last_mode", idx)

    def on_kb_toggled(self, checked):
        self.enable_keyboard = checked
        if checked:
            self.kb_check.setStyleSheet("color: #38bdf8; font-weight: bold;")
        else:
            self.kb_check.setStyleSheet("color: #64748b;")

    def on_mouse_toggled(self, checked):
        self.enable_mouse = checked
        if checked:
            self.mouse_check.setStyleSheet("color: #38bdf8; font-weight: bold;")
        else:
            self.mouse_check.setStyleSheet("color: #64748b;")

    def refresh_ports(self):
        self.port_combo.clear()
        ports = serial.tools.list_ports.comports()
        for p in ports:
            self.port_combo.addItem(f"{p.device} ({p.description})", p.device)

    def on_mode_changed(self):
        mode = '3bit' if self.mode_combo.currentIndex() == 1 else '8bit'
        if self.worker:
            self.worker.set_color_mode(mode)

    def toggle_connection(self):
        if self.worker and self.worker.isRunning():
            self.worker.stop()
            self.worker = None
            self.connect_btn.setText("🚀 Bağlan")
            self.connect_btn.setStyleSheet("background: #0284c7; color: white; font-weight: bold; padding: 6px 16px; border-radius: 4px;")
            self.fps_lbl.setText("FPS: -- | Hız: -- KB/s")
        else:
            mode_color = '3bit' if self.mode_combo.currentIndex() == 1 else '8bit'
            conn_type = self.conn_type_combo.currentIndex() # 0: TCP, 1: Serial

            if conn_type == 0:
                # Wi-Fi TCP
                host = self.ip_edit.text().strip()
                if not host:
                    QMessageBox.warning(self, "Hata", "Lütfen ESP32'nin IP adresini girin!")
                    return
                try:
                    port = int(self.port_edit.text().strip())
                except ValueError:
                    port = 8092
                
                self.settings.setValue("last_ip", host)
                self.settings.setValue("last_port", str(port))

                self.worker = TcpWorker(host, port, mode_color)

            else:
                # USB Serial
                port = self.port_combo.currentData()
                if not port:
                    QMessageBox.warning(self, "Hata", "Lütfen bir COM portu seçin!")
                    return
                baud = int(self.baud_combo.currentText())
                self.worker = SerialWorker(port, baud, mode_color)

            self.worker.frame_ready.connect(self.on_frame_ready)
            self.worker.status_updated.connect(self.on_status_updated)
            self.worker.stats_updated.connect(self.on_stats_updated)
            self.worker.start()
            self.connect_btn.setText("❌ Bağlantıyı Kes")
            self.connect_btn.setStyleSheet("background: #ef4444; color: white; font-weight: bold; padding: 6px 16px; border-radius: 4px;")
            self.screen.setFocus()

    def on_frame_ready(self, img, lines):
        self.screen.set_frame(img)

    def on_status_updated(self, msg, ok):
        self.status_lbl.setText(msg)
        if not ok and self.worker and not self.worker.isRunning():
            self.connect_btn.setText("🚀 Bağlan")
            self.connect_btn.setStyleSheet("background: #0284c7; color: white; font-weight: bold; padding: 6px 16px; border-radius: 4px;")

    def on_stats_updated(self, fps, kbps):
        self.fps_lbl.setText(f"FPS: {fps:0.1f} | Hız: {kbps:0.1f} KB/s")

    def closeEvent(self, event):
        if self.worker and self.worker.isRunning():
            self.worker.stop()
        event.accept()

if __name__ == "__main__":
    app = QApplication(sys.argv)
    window = MainWindow()
    window.show()
    sys.exit(app.exec_())
