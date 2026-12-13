#include "serial_transport.h"

#include <QCoreApplication>
#include <QHash>
#include <QJniEnvironment>
#include <QJniObject>
#include <QMetaObject>
#include <QMutex>
#include <QMutexLocker>
#include <QPointer>
#include <atomic>
#include <mutex>

namespace {
constexpr const char *BridgeClass = "org/skywalker/diag/UsbSerialBridge";

QMutex g_registryMutex;
QHash<jlong, QPointer<SerialTransport>> g_transports;
std::atomic<jlong> g_nextHandle{1};
std::once_flag g_jniRegistered;

void onNativeData(JNIEnv *env, jclass, jlong handle, jbyteArray data)
{
    if (!data)
        return;
    const jsize length = env->GetArrayLength(data);
    if (length <= 0)
        return;
    QByteArray bytes(length, Qt::Uninitialized);
    env->GetByteArrayRegion(data, 0, length, reinterpret_cast<jbyte *>(bytes.data()));

    QPointer<SerialTransport> target;
    {
        QMutexLocker lock(&g_registryMutex);
        target = g_transports.value(handle);
    }
    if (!target)
        return;
    QMetaObject::invokeMethod(target, [target, bytes = std::move(bytes)] {
        if (target)
            emit target->readyRead(bytes);
    }, Qt::QueuedConnection);
}

void onNativeError(JNIEnv *, jclass, jlong handle, jstring reason)
{
    const QString message = reason ? QJniObject(reason).toString() : QStringLiteral("USB 串口错误");
    QPointer<SerialTransport> target;
    {
        QMutexLocker lock(&g_registryMutex);
        target = g_transports.value(handle);
    }
    if (!target)
        return;
    QMetaObject::invokeMethod(target, [target, message] {
        if (target)
            emit target->failed(message);
    }, Qt::QueuedConnection);
}

void ensureJniRegistered()
{
    std::call_once(g_jniRegistered, [] {
        static const JNINativeMethod methods[] = {
            {"nativeOnData", "(J[B)V", reinterpret_cast<void *>(onNativeData)},
            {"nativeOnError", "(JLjava/lang/String;)V", reinterpret_cast<void *>(onNativeError)},
        };
        QJniEnvironment env;
        env.registerNativeMethods(BridgeClass, methods, 2);
    });
}
} // namespace

SerialTransport::SerialTransport(const QString &port, int baud, QObject *parent)
    : Transport(parent), m_name(port), m_baud(baud)
{
    ensureJniRegistered();
}

SerialTransport::~SerialTransport()
{
    close();
}

QStringList SerialTransport::ports()
{
    ensureJniRegistered();
    const QJniObject context = QNativeInterface::QAndroidApplication::context();
    if (!context.isValid())
        return {};
    const QJniObject array = QJniObject::callStaticObjectMethod(
        BridgeClass, "listPorts", "(Landroid/content/Context;)[Ljava/lang/String;",
        context.object<jobject>());
    if (!array.isValid())
        return {};
    QJniEnvironment env;
    const auto jarray = array.object<jobjectArray>();
    const jsize count = env->GetArrayLength(jarray);
    QStringList names;
    names.reserve(count);
    for (jsize i = 0; i < count; ++i) {
        jobject elem = env->GetObjectArrayElement(jarray, i);
        if (elem) {
            names.append(QJniObject(elem).toString());
            env->DeleteLocalRef(elem);
        }
    }
    return names;
}

bool SerialTransport::open(QString &error)
{
    close();
    const QJniObject context = QNativeInterface::QAndroidApplication::context();
    if (!context.isValid()) {
        error = QStringLiteral("无法获取 Android 应用上下文");
        return false;
    }

    const jlong handle = g_nextHandle.fetch_add(1);
    {
        QMutexLocker lock(&g_registryMutex);
        g_transports.insert(handle, this);
    }

    const QJniObject portArg = QJniObject::fromString(m_name);
    const QJniObject result = QJniObject::callStaticObjectMethod(
        BridgeClass, "open",
        "(Landroid/content/Context;Ljava/lang/String;IJ)Ljava/lang/String;",
        context.object<jobject>(), portArg.object<jstring>(), jint(m_baud), handle);

    const QString err = result.isValid() ? result.toString() : QStringLiteral("调用 USB 串口桥接失败");
    if (!err.isEmpty()) {
        QMutexLocker lock(&g_registryMutex);
        g_transports.remove(handle);
        error = err;
        return false;
    }
    m_handle = handle;
    m_online = true;
    return true;
}

void SerialTransport::close()
{
    const jlong handle = m_handle;
    m_handle = 0;
    const bool wasOnline = m_online;
    m_online = false;
    if (handle) {
        QMutexLocker lock(&g_registryMutex);
        g_transports.remove(handle);
    }
    if (wasOnline)
        QJniObject::callStaticMethod<void>(BridgeClass, "close", "()V");
}

bool SerialTransport::write(const QByteArray &wire)
{
    if (!m_online)
        return false;
    if (wire.isEmpty())
        return true;
    QJniEnvironment env;
    jbyteArray payload = env->NewByteArray(jsize(wire.size()));
    if (!payload)
        return false;
    env->SetByteArrayRegion(payload, 0, jsize(wire.size()),
                            reinterpret_cast<const jbyte *>(wire.constData()));
    const jboolean ok = QJniObject::callStaticMethod<jboolean>(
        BridgeClass, "write", "([B)Z", payload);
    env->DeleteLocalRef(payload);
    return ok == JNI_TRUE;
}
