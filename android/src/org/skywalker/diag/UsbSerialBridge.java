package org.skywalker.diag;

import android.app.PendingIntent;
import android.content.Context;
import android.content.Intent;
import android.hardware.usb.UsbConstants;
import android.hardware.usb.UsbDevice;
import android.hardware.usb.UsbDeviceConnection;
import android.hardware.usb.UsbEndpoint;
import android.hardware.usb.UsbInterface;
import android.hardware.usb.UsbManager;
import android.os.Build;

import java.util.ArrayList;
import java.util.Collections;
import java.util.Comparator;
import java.util.HashMap;
import java.util.List;
import java.util.Locale;

public final class UsbSerialBridge {
    private static final String ACTION_USB_PERMISSION = "org.skywalker.diag.USB_PERMISSION";
    private static final int VID_WCH = 0x1A86;
    private static final int VID_DAPLINK = 0x0D28;
    private static final int VID_STM = 0x0483;
    private static final int CTRL_TIMEOUT_MS = 1000;
    private static final int WRITE_TIMEOUT_MS = 500;
    private static final int READ_TIMEOUT_MS = 100;

    private static final Object LOCK = new Object();
    private static UsbDeviceConnection sConnection;
    private static UsbInterface sControlInterface;
    private static UsbInterface sDataInterface;
    private static UsbEndpoint sInEndpoint;
    private static UsbEndpoint sOutEndpoint;
    private static Thread sReadThread;
    private static volatile boolean sRunning;
    private static volatile long sActiveHandle;

    private UsbSerialBridge() {}

    private static native void nativeOnData(long handle, byte[] data);
    private static native void nativeOnError(long handle, String reason);

    private enum Protocol {
        CDC_ACM,
        CH34X
    }

    private static final class Probe {
        final Protocol protocol;
        final UsbInterface controlInterface;
        final UsbInterface dataInterface;
        final UsbEndpoint inEndpoint;
        final UsbEndpoint outEndpoint;

        Probe(Protocol protocol, UsbInterface controlInterface, UsbInterface dataInterface,
              UsbEndpoint inEndpoint, UsbEndpoint outEndpoint) {
            this.protocol = protocol;
            this.controlInterface = controlInterface;
            this.dataInterface = dataInterface;
            this.inEndpoint = inEndpoint;
            this.outEndpoint = outEndpoint;
        }
    }

    private static UsbEndpoint[] findBulkEndpoints(UsbInterface iface) {
        UsbEndpoint inEp = null;
        UsbEndpoint outEp = null;
        for (int i = 0; i < iface.getEndpointCount(); ++i) {
            UsbEndpoint ep = iface.getEndpoint(i);
            if (ep.getType() != UsbConstants.USB_ENDPOINT_XFER_BULK) {
                continue;
            }
            if (ep.getDirection() == UsbConstants.USB_DIR_IN && inEp == null) {
                inEp = ep;
            } else if (ep.getDirection() == UsbConstants.USB_DIR_OUT && outEp == null) {
                outEp = ep;
            }
        }
        return (inEp != null && outEp != null) ? new UsbEndpoint[] { inEp, outEp } : null;
    }

    private static boolean isCh34xVendorPid(int pid) {
        return pid == 0x7523 || pid == 0x5523 || pid == 0x7522 || pid == 0x7521 || pid == 0x5512;
    }

    private static Probe probeDevice(UsbDevice device) {
        if (device == null) {
            return null;
        }
        int count = device.getInterfaceCount();

        // 1. Prefer standard USB CDC-ACM (DAPLink, STM32 VCP, CH343/CH9102/CH342 CDC, etc.)
        UsbInterface cdcCtrl = null;
        UsbInterface cdcData = null;
        UsbEndpoint[] cdcEndpoints = null;
        for (int i = 0; i < count; ++i) {
            UsbInterface iface = device.getInterface(i);
            if (iface.getInterfaceClass() == UsbConstants.USB_CLASS_COMM
                    && iface.getInterfaceSubclass() == 0x02) {
                cdcCtrl = iface;
                // Prefer the immediately following CDC Data interface (important for composite DAPLink)
                for (int j = 0; j < count; ++j) {
                    UsbInterface candidate = device.getInterface(j);
                    if (candidate.getInterfaceClass() == UsbConstants.USB_CLASS_CDC_DATA
                            && candidate.getId() == iface.getId() + 1) {
                        UsbEndpoint[] eps = findBulkEndpoints(candidate);
                        if (eps != null) {
                            cdcData = candidate;
                            cdcEndpoints = eps;
                            break;
                        }
                    }
                }
                if (cdcData != null) {
                    break;
                }
            }
        }
        if (cdcCtrl != null && cdcData == null) {
            for (int i = 0; i < count; ++i) {
                UsbInterface candidate = device.getInterface(i);
                if (candidate.getInterfaceClass() == UsbConstants.USB_CLASS_CDC_DATA) {
                    UsbEndpoint[] eps = findBulkEndpoints(candidate);
                    if (eps != null) {
                        cdcData = candidate;
                        cdcEndpoints = eps;
                        break;
                    }
                }
            }
        }
        if (cdcCtrl != null && cdcData != null && cdcEndpoints != null) {
            return new Probe(Protocol.CDC_ACM, cdcCtrl, cdcData, cdcEndpoints[0], cdcEndpoints[1]);
        }

        // 2. WCH CH340 / CH341 vendor-specific serial
        if (device.getVendorId() == VID_WCH && (isCh34xVendorPid(device.getProductId()) || count == 1)) {
            for (int i = 0; i < count; ++i) {
                UsbInterface iface = device.getInterface(i);
                UsbEndpoint[] eps = findBulkEndpoints(iface);
                if (eps != null) {
                    return new Probe(Protocol.CH34X, null, iface, eps[0], eps[1]);
                }
            }
        }

        return null;
    }

    private static String deviceLabel(UsbDevice device, Probe probe) {
        String tag;
        int vid = device.getVendorId();
        int pid = device.getProductId();
        if (vid == VID_DAPLINK) {
            tag = "DAPLink";
        } else if (vid == VID_WCH) {
            tag = (probe.protocol == Protocol.CH34X) ? "CH340/341" : "CH343/9102";
        } else if (vid == VID_STM) {
            tag = "STM32 CDC";
        } else {
            String product = device.getProductName();
            tag = (product != null && !product.trim().isEmpty()) ? product.trim() : "USB CDC";
        }
        return String.format(Locale.US, "%s · %s (%04X:%04X)",
                device.getDeviceName(), tag, vid, pid);
    }

    public static String[] listPorts(Context context) {
        UsbManager manager = (UsbManager) context.getSystemService(Context.USB_SERVICE);
        if (manager == null) {
            return new String[0];
        }
        HashMap<String, UsbDevice> devices = manager.getDeviceList();
        List<UsbDevice> sorted = new ArrayList<>(devices.values());
        Collections.sort(sorted, new Comparator<UsbDevice>() {
            @Override
            public int compare(UsbDevice a, UsbDevice b) {
                return a.getDeviceName().compareTo(b.getDeviceName());
            }
        });
        List<String> result = new ArrayList<>();
        for (UsbDevice device : sorted) {
            Probe probe = probeDevice(device);
            if (probe != null) {
                result.add(deviceLabel(device, probe));
            }
        }
        return result.toArray(new String[0]);
    }

    private static UsbDevice findDevice(UsbManager manager, String portName) {
        String target = portName == null ? "" : portName.trim();
        int sep = target.indexOf(" · ");
        if (sep > 0) {
            target = target.substring(0, sep);
        }
        HashMap<String, UsbDevice> devices = manager.getDeviceList();
        UsbDevice exact = devices.get(target);
        if (exact != null) {
            return exact;
        }
        for (UsbDevice device : devices.values()) {
            Probe probe = probeDevice(device);
            if (probe != null && deviceLabel(device, probe).equals(portName)) {
                return device;
            }
        }
        return null;
    }

    private static boolean configureCdcAcm(UsbDeviceConnection conn, UsbInterface ctrlIface, int baud) {
        byte[] coding = new byte[] {
                (byte) (baud & 0xFF),
                (byte) ((baud >> 8) & 0xFF),
                (byte) ((baud >> 16) & 0xFF),
                (byte) ((baud >> 24) & 0xFF),
                0, // 1 stop bit
                0, // no parity
                8  // 8 data bits
        };
        int idx = ctrlIface.getId();
        int r1 = conn.controlTransfer(0x21, 0x20, 0, idx, coding, coding.length, CTRL_TIMEOUT_MS);
        int r2 = conn.controlTransfer(0x21, 0x22, 0x03, idx, null, 0, CTRL_TIMEOUT_MS);
        return r1 >= 0 && r2 >= 0;
    }

    private static int ch34xBaudIndex(int baud) {
        // Matches Linux drivers/usb/serial/ch341.c prescaler/divisor selection:
        // ps=7: 12 MHz (921600 -> 0xF387), ps=3: 6 MHz (115200 -> 0xCC83),
        // ps=2: 750 kHz, ps=1: 93.75 kHz, ps=0: 11.71875 kHz.
        double clock;
        int ps;
        if (baud > 460800) {
            clock = 12_000_000.0;
            ps = 7;
        } else if (baud > 23529) {
            clock = 6_000_000.0;
            ps = 3;
        } else if (baud > 2941) {
            clock = 750_000.0;
            ps = 2;
        } else if (baud > 367) {
            clock = 93_750.0;
            ps = 1;
        } else {
            clock = 11_718.75;
            ps = 0;
        }
        int div = (int) Math.round(clock / baud);
        if (div < 2) {
            div = 2;
        } else if (div > 256) {
            div = 256;
        }
        int a = (256 - div) & 0xFF;
        return (a << 8) | ps | 0x80;
    }

    private static boolean configureCh34x(UsbDeviceConnection conn, int baud) {
        int baudIndex = ch34xBaudIndex(baud);
        if (conn.controlTransfer(0x40, 0xA1, 0, 0, null, 0, CTRL_TIMEOUT_MS) < 0) {
            return false;
        }
        if (conn.controlTransfer(0x40, 0x9A, 0x2518, 0x00C3, null, 0, CTRL_TIMEOUT_MS) < 0) {
            return false;
        }
        if (conn.controlTransfer(0x40, 0x9A, 0x1312, baudIndex, null, 0, CTRL_TIMEOUT_MS) < 0) {
            return false;
        }
        if (conn.controlTransfer(0x40, 0x9A, 0x0F2C, 0x0000, null, 0, CTRL_TIMEOUT_MS) < 0) {
            return false;
        }
        // Assert DTR + RTS (active low on CH340/CH341)
        if (conn.controlTransfer(0x40, 0xA4, (~(0x20 | 0x40)) & 0xFF, 0, null, 0, CTRL_TIMEOUT_MS) < 0) {
            return false;
        }
        return true;
    }

    public static String open(Context context, String portName, int baud, long handle) {
        close();
        UsbManager manager = (UsbManager) context.getSystemService(Context.USB_SERVICE);
        if (manager == null) {
            return "当前设备不支持 USB Host";
        }
        UsbDevice device = findDevice(manager, portName);
        if (device == null) {
            return "未找到指定的 USB 串口设备，请刷新端口列表";
        }
        Probe probe = probeDevice(device);
        if (probe == null) {
            return "该 USB 设备不是支持的 CDC-ACM 或 CH34x 串口";
        }
        if (!manager.hasPermission(device)) {
            Intent intent = new Intent(ACTION_USB_PERMISSION);
            intent.setPackage(context.getPackageName());
            int flags = PendingIntent.FLAG_UPDATE_CURRENT;
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
                flags |= PendingIntent.FLAG_MUTABLE;
            }
            PendingIntent pending = PendingIntent.getBroadcast(context, 0, intent, flags);
            manager.requestPermission(device, pending);
            return "请在系统弹窗中允许 USB 访问权限";
        }

        UsbDeviceConnection conn = manager.openDevice(device);
        if (conn == null) {
            return "无法打开 USB 设备连接";
        }
        if (probe.controlInterface != null && !conn.claimInterface(probe.controlInterface, true)) {
            conn.close();
            return "无法占用 USB 控制接口";
        }
        if (!conn.claimInterface(probe.dataInterface, true)) {
            if (probe.controlInterface != null) {
                conn.releaseInterface(probe.controlInterface);
            }
            conn.close();
            return "无法占用 USB 数据接口";
        }

        boolean configured = (probe.protocol == Protocol.CDC_ACM)
                ? configureCdcAcm(conn, probe.controlInterface, baud)
                : configureCh34x(conn, baud);
        if (!configured) {
            conn.releaseInterface(probe.dataInterface);
            if (probe.controlInterface != null) {
                conn.releaseInterface(probe.controlInterface);
            }
            conn.close();
            return "配置 USB 串口波特率失败";
        }

        synchronized (LOCK) {
            sConnection = conn;
            sControlInterface = probe.controlInterface;
            sDataInterface = probe.dataInterface;
            sInEndpoint = probe.inEndpoint;
            sOutEndpoint = probe.outEndpoint;
            sActiveHandle = handle;
            sRunning = true;
            sReadThread = new Thread(new Runnable() {
                @Override
                public void run() {
                    readLoop(conn, probe.inEndpoint, handle);
                }
            }, "SkyWalkerUsbRead");
            sReadThread.start();
        }
        return "";
    }

    private static void readLoop(UsbDeviceConnection conn, UsbEndpoint inEp, long handle) {
        int packetSize = Math.max(64, inEp.getMaxPacketSize());
        byte[] buffer = new byte[Math.max(4096, packetSize * 8)];
        int consecutiveErrors = 0;
        while (sRunning && sActiveHandle == handle) {
            int n = conn.bulkTransfer(inEp, buffer, buffer.length, READ_TIMEOUT_MS);
            if (!sRunning || sActiveHandle != handle) {
                break;
            }
            if (n > 0) {
                consecutiveErrors = 0;
                byte[] chunk = new byte[n];
                System.arraycopy(buffer, 0, chunk, 0, n);
                nativeOnData(handle, chunk);
            } else if (n < 0) {
                // On Android, bulkTransfer returns -1 on both timeout and disconnect.
                // Check whether the connection is still usable by checking raw descriptors.
                if (conn.getRawDescriptors() == null) {
                    nativeOnError(handle, "USB 串口已断开");
                    break;
                }
                if (++consecutiveErrors > 1000) {
                    consecutiveErrors = 0;
                }
            }
        }
    }

    public static boolean write(byte[] data) {
        if (data == null || data.length == 0) {
            return true;
        }
        UsbDeviceConnection conn;
        UsbEndpoint outEp;
        synchronized (LOCK) {
            if (!sRunning || sConnection == null || sOutEndpoint == null) {
                return false;
            }
            conn = sConnection;
            outEp = sOutEndpoint;
        }
        int offset = 0;
        while (offset < data.length) {
            int len = Math.min(data.length - offset, 16384);
            byte[] slice;
            if (offset == 0 && len == data.length) {
                slice = data;
            } else {
                slice = new byte[len];
                System.arraycopy(data, offset, slice, 0, len);
            }
            int written = conn.bulkTransfer(outEp, slice, slice.length, WRITE_TIMEOUT_MS);
            if (written <= 0) {
                return false;
            }
            offset += written;
        }
        return true;
    }

    public static void close() {
        Thread thread;
        UsbDeviceConnection conn;
        UsbInterface ctrlIface;
        UsbInterface dataIface;
        synchronized (LOCK) {
            sRunning = false;
            sActiveHandle = 0;
            thread = sReadThread;
            sReadThread = null;
            conn = sConnection;
            sConnection = null;
            ctrlIface = sControlInterface;
            sControlInterface = null;
            dataIface = sDataInterface;
            sDataInterface = null;
            sInEndpoint = null;
            sOutEndpoint = null;
        }
        if (thread != null && thread != Thread.currentThread()) {
            try {
                thread.join(300);
            } catch (InterruptedException ignored) {
                Thread.currentThread().interrupt();
            }
        }
        if (conn != null) {
            if (dataIface != null) {
                conn.releaseInterface(dataIface);
            }
            if (ctrlIface != null) {
                conn.releaseInterface(ctrlIface);
            }
            conn.close();
        }
    }
}
