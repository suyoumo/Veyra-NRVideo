#pragma once

#include <QObject>
#include <QElapsedTimer>
#include <QJsonObject>
#include <QTcpServer>
#include <functional>

#include <memory>

namespace veyra::ui {

enum class CaptureControlAction { Screenshot, RecordStart, RecordStop, ReplaySave };
enum class CaptureControlResult { Accepted, Unchanged, Busy, Unavailable };

// Local HTTP endpoint the browser extension talks to.
//
//   GET  /ping          -> {"ok":true,"app":"veyra"}   (extension uses it to detect Veyra)
//   POST /play          -> {"ok":true}                  body: {"url":"https://..."}
//   POST /ps5/wake      -> {"ok":true,"action":"ps5-wake"}
//                          wakes the saved PS5 with the Remote Play wakeup packet
//                          (port 987). No body; the console must be in rest mode.
//   POST /ps5/ps[?hold=ms&bit=n] -> {"ok":true,"action":"ps5-ps","bit":n,"hold":ms}
//                          injects a synthetic button press (default 120 ms, bit 15
//                          = PS) into the controller-only Remote Play session.
//
// Loopback only, bounded HTTP framing, extension-origin/Host validation; queued
// handler receives only validated HTTP(S) playback requests. No wildcard CORS.
class PlaybackServer : public QObject {
    Q_OBJECT
public:
    using PlayHandler=std::function<void(const QString&)>;
    using WakeHandler=std::function<void()>;
    using PressHandler=std::function<void(int bit,int holdMs)>;
    using ControlHandler = std::function<CaptureControlResult(CaptureControlAction)>;
    using StateHandler = std::function<QJsonObject()>;
    explicit PlaybackServer(PlayHandler handler, QObject* parent = nullptr);
    ~PlaybackServer() override;

    // PS5 wake / synthetic button endpoints; main.cpp wires them to QmlPlayerBridge.
    void setPs5Handlers(WakeHandler wake, PressHandler press);

    bool listen(quint16 port = 0);
    quint16 serverPort() const { return server_.serverPort(); }

    void setControlHandlers(ControlHandler control, StateHandler state);
    bool setControlEnabled(bool enabled);
    bool controlAvailable() const { return server_.isListening() && control_ && state_; }
    bool controlEnabled() const { return !controlToken_.isEmpty(); }
    QByteArray controlToken() const { return controlToken_; }

signals:
    void controlChanged();

private:
    void onNewConnection();
    void handleRequest(QTcpSocket* socket, const QByteArray& request);
    void handleControl(QTcpSocket* socket, const QByteArray& method, const QByteArray& path,
                       const QByteArray& authorization, const QByteArray& contentType, const QByteArray& body);
    static void respond(QTcpSocket* socket, int status, const QByteArray& body, const QByteArray& origin={});

    PlayHandler handler_;
    WakeHandler wake_;
    PressHandler press_;
    QTcpServer server_;
    unsigned activeConnections_=0;
    ControlHandler control_;
    StateHandler state_;
    QByteArray controlToken_;
    quint64 controlGeneration_ = 0;
    bool controlPending_ = false;
    QElapsedTimer lastControlRead_, lastControlWrite_;
};

} // namespace veyra::ui
