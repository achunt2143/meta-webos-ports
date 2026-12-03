// SPDX-License-Identifier: GPL-3.0-or-later
/*
 * halium-torch-bridge: the flash LED as a torch, for devices whose flash is only reachable through
 * the Android camera HAL (Pixel 6a: LM3644 behind LWIS, no /sys/class/leds node).
 *
 * nyx's torch module (nyxLedTorch) can drive "an on/off switch file": a path in /etc/nyx.conf
 * [module.led] torch_path that names a plain file gets "1" or "0" written to it. This daemon owns
 * such a file (/run/torch-bridge/switch) and turns every write into
 * android.hardware.camera.device.ICameraDevice.setTorchMode(on) on the camera provider, over
 * gbinder. nyx and torchd need no change.
 *
 * The provider's camera ids are tried in order and the first whose setTorchMode succeeds is used
 * (a camera without a flash answers OPERATION_NOT_SUPPORTED). If the provider goes away or a call
 * fails, the next write looks for it again. The torch is switched off when the daemon stops.
 *
 *   halium-torch-bridge [--file PATH] [--provider FQNAME] [--camera ID]
 */

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/inotify.h>
#include <sys/stat.h>
#include <unistd.h>

#include <glib.h>
#include <glib-unix.h>
#include <gbinder.h>

#define PROVIDER_IFACE "android.hardware.camera.provider.ICameraProvider"
#define DEVICE_IFACE   "android.hardware.camera.device.ICameraDevice"

/* AIDL transaction codes are FIRST_CALL_TRANSACTION + the method's position in the .aidl file.
 * ICameraProvider (frozen v3): 1 setCallback 2 getVendorTags 3 getCameraIdList 4 getCameraDeviceInterface.
 * ICameraDevice: 1 getCameraCharacteristics 2 getPhysicalCameraCharacteristics 3 getResourceCost
 * 4 isStreamCombinationSupported 5 open 6 openInjectionSession 7 setTorchMode. */
#define TX_PROVIDER_GET_CAMERA_ID_LIST          (GBINDER_FIRST_CALL_TRANSACTION + 2)
#define TX_PROVIDER_GET_CAMERA_DEVICE_INTERFACE (GBINDER_FIRST_CALL_TRANSACTION + 3)
#define TX_DEVICE_SET_TORCH_MODE                (GBINDER_FIRST_CALL_TRANSACTION + 6)

#define STATUS_OPERATION_NOT_SUPPORTED 4 /* android.hardware.camera.common.Status */

static const char *opt_file = "/run/torch-bridge/switch";
static const char *opt_provider = PROVIDER_IFACE "/internal/0";
static const char *opt_camera = NULL;

static GMainLoop *loop;
static GBinderServiceManager *sm;
static GBinderRemoteObject *provider_remote;
static GBinderClient *provider_client;
static GBinderClient *torch_client;     /* ICameraDevice that has the flash */
static char *torch_camera;
static gulong provider_death_id;
static gboolean torch_is_on;

/* Every non-oneway AIDL reply starts with an exception header. Returns 0 for none, else the
 * service-specific code (>0) or a negative binder exception code. */
static int aidl_status(GBinderReader *reader)
{
    gint32 ex = -1;

    if (!gbinder_reader_read_int32(reader, &ex)) {
        return -1000;
    }
    if (ex == 0) {
        return 0;
    }
    char *msg = gbinder_reader_read_string16(reader);
    gint32 stack = 0, service = 0;

    gbinder_reader_read_int32(reader, &stack);
    if (ex == -8) {
        gbinder_reader_read_int32(reader, &service);
    }
    g_message("AIDL exception %d%s%d: %s", ex, ex == -8 ? " service-specific " : "", service, msg ? msg : "");
    g_free(msg);
    return ex == -8 ? service : ex;
}

static void drop_torch(void)
{
    if (torch_client) {
        gbinder_client_unref(torch_client);
        torch_client = NULL;
    }
    g_free(torch_camera);
    torch_camera = NULL;
}

static void drop_provider(void)
{
    drop_torch();
    if (provider_client) {
        gbinder_client_unref(provider_client);
        provider_client = NULL;
    }
    if (provider_remote) {
        if (provider_death_id) {
            gbinder_remote_object_remove_handler(provider_remote, provider_death_id);
        }
        provider_death_id = 0;
        gbinder_remote_object_unref(provider_remote);
        provider_remote = NULL;
    }
}

static void provider_died(GBinderRemoteObject *obj, void *user_data)
{
    g_message("the camera provider died; will look for it again on the next write");
    provider_death_id = 0;
    drop_provider();
}

static gboolean connect_provider(void)
{
    int status = 0;

    if (provider_client) {
        return TRUE;
    }
    if (!sm) {
        sm = gbinder_servicemanager_new(GBINDER_DEFAULT_BINDER);
        if (!sm) {
            g_warning("cannot open %s", GBINDER_DEFAULT_BINDER);
            return FALSE;
        }
    }
    provider_remote = gbinder_remote_object_ref(gbinder_servicemanager_get_service_sync(sm, opt_provider, &status));
    if (!provider_remote) {
        g_warning("no service %s (status %d)", opt_provider, status);
        return FALSE;
    }
    provider_death_id = gbinder_remote_object_add_death_handler(provider_remote, provider_died, NULL);
    provider_client = gbinder_client_new(provider_remote, PROVIDER_IFACE);
    return TRUE;
}

/* setTorchMode(on) on one ICameraDevice: 0 = done, >0 service code, <0 transport trouble */
static int device_set_torch(GBinderClient *dev, gboolean on)
{
    GBinderLocalRequest *req = gbinder_client_new_request(dev);
    GBinderWriter writer;
    int status = 0, rc;

    gbinder_local_request_init_writer(req, &writer);
    gbinder_writer_append_bool(&writer, on);
    GBinderRemoteReply *reply = gbinder_client_transact_sync_reply(dev, TX_DEVICE_SET_TORCH_MODE, req, &status);

    gbinder_local_request_unref(req);
    if (!reply || status != GBINDER_STATUS_OK) {
        g_warning("setTorchMode transaction failed, status %d", status);
        if (reply) {
            gbinder_remote_reply_unref(reply);
        }
        return -1;
    }
    GBinderReader reader;

    gbinder_remote_reply_init_reader(reply, &reader);
    rc = aidl_status(&reader);
    gbinder_remote_reply_unref(reply);
    return rc;
}

static GBinderClient *device_client(const char *camera_id)
{
    GBinderLocalRequest *req = gbinder_client_new_request(provider_client);
    GBinderWriter writer;
    int status = 0;

    gbinder_local_request_init_writer(req, &writer);
    gbinder_writer_append_string16(&writer, camera_id);
    GBinderRemoteReply *reply = gbinder_client_transact_sync_reply(provider_client,
        TX_PROVIDER_GET_CAMERA_DEVICE_INTERFACE, req, &status);

    gbinder_local_request_unref(req);
    if (!reply || status != GBINDER_STATUS_OK) {
        if (reply) {
            gbinder_remote_reply_unref(reply);
        }
        return NULL;
    }
    GBinderReader reader;
    GBinderClient *client = NULL;

    gbinder_remote_reply_init_reader(reply, &reader);
    if (aidl_status(&reader) == 0) {
        GBinderRemoteObject *obj = gbinder_reader_read_object(&reader);

        if (obj) {
            client = gbinder_client_new(obj, DEVICE_IFACE);
            gbinder_remote_object_unref(obj);
        }
    }
    gbinder_remote_reply_unref(reply);
    return client;
}

static char **camera_ids(void)
{
    GBinderRemoteReply *reply;
    GBinderReader reader;
    int status = 0;
    gint32 count = 0;
    GPtrArray *ids = g_ptr_array_new();

    reply = gbinder_client_transact_sync_reply(provider_client, TX_PROVIDER_GET_CAMERA_ID_LIST, NULL, &status);
    if (reply && status == GBINDER_STATUS_OK) {
        gbinder_remote_reply_init_reader(reply, &reader);
        if (aidl_status(&reader) == 0 && gbinder_reader_read_int32(&reader, &count)) {
            for (gint32 i = 0; i < count; i++) {
                char *id = gbinder_reader_read_string16(&reader);

                if (id) {
                    g_ptr_array_add(ids, id);
                }
            }
        }
    }
    if (reply) {
        gbinder_remote_reply_unref(reply);
    }
    g_ptr_array_add(ids, NULL);
    return (char **) g_ptr_array_free(ids, FALSE);
}

/* Find the camera that has the flash and keep its ICameraDevice. */
static gboolean find_torch(gboolean on)
{
    char **ids = camera_ids();
    gboolean found = FALSE;

    for (char **id = ids; *id && !found; id++) {
        if (opt_camera && strcmp(*id, opt_camera) != 0 && !g_str_has_suffix(*id, opt_camera)) {
            continue;
        }
        GBinderClient *dev = device_client(*id);

        if (!dev) {
            continue;
        }
        int rc = device_set_torch(dev, on);

        if (rc == 0) {
            torch_client = dev;
            torch_camera = g_strdup(*id);
            torch_is_on = on;
            g_message("torch is camera %s (%s)", *id, on ? "on" : "off");
            found = TRUE;
        } else {
            g_message("camera %s: setTorchMode -> %d", *id, rc);
            gbinder_client_unref(dev);
        }
    }
    g_strfreev(ids);
    return found;
}

static void apply(gboolean on)
{
    if (!torch_client) {
        if (!connect_provider() || !find_torch(on)) {
            g_warning("no torch (flash) on the camera provider");
            return;
        }
        return;
    }
    int rc = device_set_torch(torch_client, on);

    if (rc != 0) {
        /* the provider may have restarted: forget everything and look again once */
        g_message("setTorchMode(%d) failed (%d), looking for the torch again", on, rc);
        drop_provider();
        if (connect_provider() && find_torch(on)) {
            return;
        }
        return;
    }
    torch_is_on = on;
    g_message("torch %s", on ? "on" : "off");
}

static void read_and_apply(void)
{
    char buf[32] = { 0 };
    int fd = open(opt_file, O_RDONLY | O_CLOEXEC);

    if (fd < 0) {
        return;
    }
    ssize_t n = read(fd, buf, sizeof(buf) - 1);

    close(fd);
    if (n <= 0) {
        return;
    }
    gboolean on = atoi(buf) > 0;

    if (on != torch_is_on || !torch_client) {
        apply(on);
    }
}

static gboolean inotify_cb(gint fd, GIOCondition cond, gpointer data)
{
    char buf[4096] __attribute__((aligned(8)));
    ssize_t n = read(fd, buf, sizeof(buf));
    gboolean ours = FALSE;
    char *base = g_path_get_basename(opt_file);

    for (char *p = buf; n > 0 && p < buf + n;) {
        struct inotify_event *ev = (struct inotify_event *) p;

        if (ev->len && strcmp(ev->name, base) == 0) {
            ours = TRUE;
        }
        p += sizeof(*ev) + ev->len;
    }
    g_free(base);
    if (ours) {
        read_and_apply();
    }
    return G_SOURCE_CONTINUE;
}

static gboolean on_signal(gpointer data)
{
    g_message("stopping");
    if (torch_client && torch_is_on) {
        device_set_torch(torch_client, FALSE);
    }
    g_main_loop_quit(loop);
    return G_SOURCE_REMOVE;
}

int main(int argc, char **argv)
{
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--file") && i + 1 < argc) {
            opt_file = argv[++i];
        } else if (!strcmp(argv[i], "--provider") && i + 1 < argc) {
            opt_provider = argv[++i];
        } else if (!strcmp(argv[i], "--camera") && i + 1 < argc) {
            opt_camera = argv[++i];
        } else {
            fprintf(stderr, "usage: %s [--file PATH] [--provider FQNAME] [--camera ID]\n", argv[0]);
            return 2;
        }
    }

    char *dir = g_path_get_dirname(opt_file);

    g_mkdir_with_parents(dir, 0755);
    if (access(opt_file, F_OK) != 0) {
        int fd = open(opt_file, O_WRONLY | O_CREAT | O_CLOEXEC, 0666);

        if (fd >= 0) {
            if (write(fd, "0\n", 2) < 0) { /* best effort */ }
            close(fd);
        }
    }
    chmod(opt_file, 0666);

    int ifd = inotify_init1(IN_CLOEXEC | IN_NONBLOCK);

    if (ifd < 0 || inotify_add_watch(ifd, dir, IN_CLOSE_WRITE | IN_MODIFY | IN_MOVED_TO | IN_CREATE) < 0) {
        perror("inotify");
        return 1;
    }
    g_free(dir);

    loop = g_main_loop_new(NULL, FALSE);
    g_unix_fd_add(ifd, G_IO_IN, inotify_cb, NULL);
    g_unix_signal_add(SIGTERM, on_signal, NULL);
    g_unix_signal_add(SIGINT, on_signal, NULL);

    g_message("watching %s", opt_file);
    read_and_apply();            /* whatever was written before we started */
    g_main_loop_run(loop);

    drop_provider();
    if (sm) {
        gbinder_servicemanager_unref(sm);
    }
    return 0;
}
