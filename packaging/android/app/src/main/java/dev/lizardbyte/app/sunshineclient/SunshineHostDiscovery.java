package dev.lizardbyte.app.sunshineclient;

import android.content.Context;
import android.content.pm.PackageManager;
import android.net.ConnectivityManager;
import android.net.LinkProperties;
import android.net.Network;
import android.net.nsd.NsdManager;
import android.net.nsd.NsdServiceInfo;
import android.net.wifi.WifiManager;
import android.os.Build;
import android.os.ext.SdkExtensions;

import java.net.Inet6Address;
import java.net.NetworkInterface;
import java.net.SocketException;
import java.net.InetAddress;
import java.util.ArrayList;
import java.util.Collections;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;

/** One bounded scan using Android's Network Service Discovery API. */
@SuppressWarnings("deprecation") // The resolve listener also supports Android versions before SDK 34.
final class SunshineHostDiscovery implements NsdManager.DiscoveryListener {
    private final NsdManager manager;
    private final ConnectivityManager connectivity;
    private final CountDownLatch stopped = new CountDownLatch(1);
    private final Map<String, NsdServiceInfo> pending = new LinkedHashMap<>();
    private final Map<String, NsdServiceInfo> resolved = new LinkedHashMap<>();
    private NsdManager.ResolveListener resolving;
    private String activeService;
    private String error = "";
    private boolean closed;

    private SunshineHostDiscovery(NsdManager manager, ConnectivityManager connectivity) {
        this.manager = manager;
        this.connectivity = connectivity;
    }

    /** Returns an error string followed by zero or more name, address and HTTP port triples. */
    static String[] discover(Context context, int timeoutMilliseconds) {
        NsdManager manager = context.getSystemService(NsdManager.class);
        if (manager == null) {
            return new String[] {"Android Network Service Discovery is unavailable"};
        }
        SunshineHostDiscovery scan = new SunshineHostDiscovery(manager, context.getSystemService(ConnectivityManager.class));
        WifiManager.MulticastLock wifiLock = null;
        boolean started = false;
        try {
            if (!hasManagedMulticast() && context.getPackageManager().hasSystemFeature(PackageManager.FEATURE_WIFI)) {
                WifiManager wifi = context.getApplicationContext().getSystemService(WifiManager.class);
                if (wifi != null) {
                    wifiLock = wifi.createMulticastLock("Sunshine host discovery");
                    wifiLock.acquire();
                }
            }
            manager.discoverServices("_nvstream._tcp", NsdManager.PROTOCOL_DNS_SD, scan);
            started = true;
            scan.stopped.await(timeoutMilliseconds, TimeUnit.MILLISECONDS);
        } catch (InterruptedException interrupted) {
            Thread.currentThread().interrupt();
        } catch (RuntimeException failure) {
            return new String[] {"Could not start Android host discovery: " + failure.getMessage()};
        } finally {
            scan.close(started);
            if (wifiLock != null && wifiLock.isHeld()) {
                wifiLock.release();
            }
        }
        return scan.snapshot();
    }

    /** Newer NSD implementations manage foreground multicast reception themselves. */
    private static boolean hasManagedMulticast() {
        return Build.VERSION.SDK_INT >= 33 && SdkExtensions.getExtensionVersion(33) >= 7;
    }

    /** Keep same-named instances found on different Android networks separate. */
    private static String serviceKey(NsdServiceInfo service) {
        Network network = Build.VERSION.SDK_INT >= 33 ? service.getNetwork() : null;
        return network + ":" + service.getServiceName();
    }

    /** Stop the browse and cancel any outstanding resolve supported by the platform. */
    private void close(boolean started) {
        NsdManager.ResolveListener active;
        synchronized (this) {
            closed = true;
            active = resolving;
            pending.clear();
        }
        if (active != null && hasManagedMulticast()) {
            try {
                manager.stopServiceResolution(active);
            } catch (IllegalArgumentException ignored) {
                // The resolution completed concurrently.
            }
        }
        if (started) {
            try {
                manager.stopServiceDiscovery(this);
            } catch (IllegalArgumentException ignored) {
                // NSD already removed the listener after a failed start.
            }
        }
    }

    /** Return a numeric address, finding the interface for a link-local result when NSD omitted it. */
    private String scopedAddress(NsdServiceInfo service, InetAddress address) {
        if (address == null || address.isAnyLocalAddress() || address.isMulticastAddress()) {
            return null;
        }
        if (!(address instanceof Inet6Address) || !address.isLinkLocalAddress()) {
            return address.getHostAddress();
        }
        Inet6Address ipv6 = (Inet6Address) address;
        String text = ipv6.getHostAddress();
        int percent = text.indexOf('%');
        if (percent >= 0) {
            text = text.substring(0, percent);
        }
        if (ipv6.getScopeId() != 0) {
            return text + "%" + ipv6.getScopeId();
        }
        if (connectivity == null) {
            return null;
        }
        Network network = Build.VERSION.SDK_INT >= 33 ? service.getNetwork() : connectivity.getActiveNetwork();
        LinkProperties link = network == null ? null : connectivity.getLinkProperties(network);
        if (link == null || link.getInterfaceName() == null) {
            return null;
        }
        try {
            NetworkInterface adapter = NetworkInterface.getByName(link.getInterfaceName());
            return adapter == null || adapter.getIndex() <= 0 ? null : text + "%" + adapter.getIndex();
        } catch (SocketException error) {
            return null;
        }
    }

    /** Convert the completed scan to scoped IP endpoints for the native client. */
    private synchronized String[] snapshot() {
        List<String> values = new ArrayList<>();
        values.add(error);
        for (NsdServiceInfo service : resolved.values()) {
            List<InetAddress> addresses = Build.VERSION.SDK_INT >= 34
                ? service.getHostAddresses() : Collections.singletonList(service.getHost());
            for (InetAddress address : addresses) {
                String endpoint = scopedAddress(service, address);
                if (endpoint != null && service.getPort() > 0) {
                    values.add(service.getServiceName());
                    values.add(endpoint);
                    values.add(Integer.toString(service.getPort()));
                }
            }
        }
        return values.toArray(new String[0]);
    }

    /** Resolve pending instances one at a time for NSD implementations that reject parallel resolves. */
    private void resolveNext() {
        while (!closed && resolving == null && !pending.isEmpty()) {
            Map.Entry<String, NsdServiceInfo> next = pending.entrySet().iterator().next();
            String key = next.getKey();
            NsdServiceInfo service = pending.remove(key);
            resolving = new NsdManager.ResolveListener() {
                @Override
                public void onResolveFailed(NsdServiceInfo info, int code) {
                    resolutionFinished(this, key, null);
                }

                @Override
                public void onServiceResolved(NsdServiceInfo info) {
                    resolutionFinished(this, key, info);
                }
            };
            activeService = key;
            try {
                manager.resolveService(service, resolving);
            } catch (RuntimeException failure) {
                resolving = null;
                activeService = null;
            }
        }
    }

    /** Store a still-present resolution and advance the queue. */
    private synchronized void resolutionFinished(NsdManager.ResolveListener listener, String key, NsdServiceInfo info) {
        if (closed || resolving != listener) {
            return;
        }
        if (info != null && key.equals(activeService)) {
            resolved.put(key, info);
        }
        resolving = null;
        activeService = null;
        resolveNext();
    }

    @Override
    public synchronized void onServiceFound(NsdServiceInfo service) {
        String key = serviceKey(service);
        if (!closed && pending.size() + resolved.size() < 256 && !key.equals(activeService) && !resolved.containsKey(key)) {
            pending.putIfAbsent(key, service);
            resolveNext();
        }
    }

    @Override
    public synchronized void onServiceLost(NsdServiceInfo service) {
        String key = serviceKey(service);
        pending.remove(key);
        resolved.remove(key);
        if (key.equals(activeService)) {
            activeService = null;
        }
    }

    @Override
    public synchronized void onStartDiscoveryFailed(String type, int code) {
        error = "Android host discovery failed (" + code + ")";
        stopped.countDown();
    }

    @Override
    public void onDiscoveryStarted(String type) {
    }

    @Override
    public void onDiscoveryStopped(String type) {
        stopped.countDown();
    }

    @Override
    public void onStopDiscoveryFailed(String type, int code) {
        stopped.countDown();
    }
}
