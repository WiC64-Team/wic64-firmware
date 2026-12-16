#include "webserver.h"
#include "connection.h"
#include "settings.h"
#include "utilities.h"

#define WEBSERVER_LOOP_INTERVAL 10

namespace WiC64 {
    const char* Webserver::TAG = "SERVER";

    extern Webserver *webserver;
    extern Connection *connection;
    extern Settings *settings;

    // Log streaming: logVprintf() copies every log line into logStream while
    // a client is attached, logStreamTask() writes it to the client socket.
    // The vprintf hook must never block or touch the network, since WiFi and
    // lwip log through it as well.
    static vprintf_like_t uartVprintf;
    static StreamBufferHandle_t logStream;
    static SemaphoreHandle_t logMutex;
    static QueueHandle_t logClients;
    static volatile bool logStreaming = false;
    static uint32_t logLinesDropped = 0;
    static char logLine[512];

    Webserver::Webserver() {
        logStream = xStreamBufferCreate(4096, 1);
        logMutex = xSemaphoreCreateMutex();
        logClients = xQueueCreate(1, sizeof(WiFiClient*));
        xTaskCreatePinnedToCore(logStreamTask, "LOGSTREAM", 3072, NULL, 2, NULL, 0);
        uartVprintf = esp_log_set_vprintf(logVprintf);

        m_arduinoWebServer = new WebServer(80);
        m_arduinoWebServer->on("/", request);
        m_arduinoWebServer->on("/log", streamLog);
        m_arduinoWebServer->on("/logviewer", viewLog);
        m_arduinoWebServer->begin();

        loop_ms = millis();

        ESP_LOGI(TAG, "Webserver initialized, listening on port 80");
    }

    void Webserver::loop(void) {
        if (millis() - loop_ms >= WEBSERVER_LOOP_INTERVAL) {
            loop_ms = millis();

            m_arduinoWebServer->handleClient();
        }
    }

    void Webserver::reply(const String &response) {
        m_arduinoWebServer->send(200, "text/html", response);
    }

    void Webserver::reloadAndClearQueryString(void) {
        reply("<script>document.location.href='/';</script>");
    }

    const String &Webserver::header() {
        static String header =
            "<html><head><title>" WIC64_VERSION_STRING "</title></head>"
            "<body>"
            "<h3>" WIC64_VERSION_STRING "</h3>";
        return header;
    }

    void Webserver::request(void) {
        WebServer *server = webserver->arduinoWebserver();
        String wifi;

        if (server->hasArg("level") && !setLoglevel(server->arg("level"))) {
            goto ERROR;
        }

        if (server->hasArg("disconnect")) {
            webserver->reloadAndClearQueryString();
            xTaskCreatePinnedToCore(disconnectTask, "DISCONNECT", 4096, NULL, 5, NULL, 0);
            return;
        }

        if (server->hasArg("factory_reset")) {
            webserver->reloadAndClearQueryString();
            xTaskCreatePinnedToCore(factoryResetTask, "FACTORYRESET", 4096, NULL, 5, NULL, 0);
            return;
        }

        webserver->reply(
            webserver->header() +

            "<p>Current loglevel: <strong>" +
            log_level_to_string(esp_log_level_get(WiC64::TAG)) +
            "</strong></p>"

            "<ul>"
            "<li><a href='/?level=NONE'>NONE</a></li>"
            "<li><a href='/?level=ERROR'>ERROR</a></li>"
            "<li><a href='/?level=WARN'>WARN</a></li>"
            "<li><a href='/?level=INFO'>INFO</a></li>"
            "<li><a href='/?level=DEBUG'>DEBUG</a></li>"
            "<li><a href='/?level=VERBOSE'>VERBOSE</a></li>"
            "</ul>"

            "<p><a href='/logviewer'>Log viewer</a><br/><small>(or from a terminal: curl -N http://&lt;ip-address&gt;/log?level=INFO)</small></p>"
            "<p><a href='/?disconnect=1'>Disconnect WiFi</a><br/><small>(reset ESP to reconnect)</small></p>"
            "<p><a href='/?factory_reset=1'>Factory Reset</a><br/><small>(erase all settings from flash and reset)</small></p>"
            + webserver->footer()
        );
        return;

    ERROR:
        webserver->reply("Usage: /?level=&lt;NONE|ERROR|WARN|INFO|DEBUG|VERBOSE&gt;");
    }

    bool Webserver::setLoglevel(String level) {
        level.toUpperCase();

        if (level == "NONE"   ) WiC64::loglevel(ESP_LOG_NONE);    else
        if (level == "ERROR"  ) WiC64::loglevel(ESP_LOG_ERROR);   else
        if (level == "WARN"   ) WiC64::loglevel(ESP_LOG_WARN);    else
        if (level == "INFO"   ) WiC64::loglevel(ESP_LOG_INFO);    else
        if (level == "DEBUG"  ) WiC64::loglevel(ESP_LOG_DEBUG);   else
        if (level == "VERBOSE") WiC64::loglevel(ESP_LOG_VERBOSE); else return false;

        return true;
    }

    void Webserver::streamLog(void) {
        WebServer *server = webserver->arduinoWebserver();

        if (server->hasArg("level") && !setLoglevel(server->arg("level"))) {
            server->send(400, "text/plain", "Usage: /log?level=<NONE|ERROR|WARN|INFO|DEBUG|VERBOSE>\n");
            return;
        }

        // Write the response header manually and hand a copy of the client
        // to logStreamTask(). The socket stays open as long as a copy of the
        // WiFiClient exists, the WebServer itself only drops its reference.
        WiFiClient *client = new WiFiClient(server->client());

        client->print(
            "HTTP/1.1 200 OK\r\n"
            "Content-Type: text/plain; charset=utf-8\r\n"
            "Cache-Control: no-cache\r\n"
            "X-Content-Type-Options: nosniff\r\n"
            "Connection: close\r\n"
            "\r\n");

        if (xQueueSend(logClients, &client, 0) != pdTRUE) {
            delete client;
        }
    }

    int Webserver::logVprintf(const char *format, va_list args) {
        if (logStreaming && !xPortInIsrContext() && xSemaphoreTake(logMutex, 0) == pdTRUE) {
            va_list copy;
            va_copy(copy, args);
            int len = vsnprintf(logLine, sizeof(logLine), format, copy);
            va_end(copy);

            if (len >= (int) sizeof(logLine)) {
                len = sizeof(logLine) - 1;
                logLine[len - 1] = '\n';
            }

            if (len > 0) {
                if (xStreamBufferSpacesAvailable(logStream) < (size_t) len + 64) {
                    logLinesDropped++;
                } else {
                    if (logLinesDropped > 0) {
                        char notice[64];
                        int n = snprintf(notice, sizeof(notice), "[%u log lines dropped]\n", (unsigned) logLinesDropped);
                        xStreamBufferSend(logStream, notice, n, 0);
                        logLinesDropped = 0;
                    }
                    xStreamBufferSend(logStream, logLine, len, 0);
                }
            }
            xSemaphoreGive(logMutex);
        }
        return uartVprintf(format, args);
    }

    void Webserver::logStreamTask(void*) {
        static char chunk[512];
        WiFiClient *client = NULL;
        WiFiClient *incoming;

        while (true) {
            if (xQueueReceive(logClients, &incoming, client == NULL ? portMAX_DELAY : 0) == pdTRUE) {
                // a new client replaces the current one
                if (client != NULL) {
                    delete client;
                }
                client = incoming;

                xSemaphoreTake(logMutex, portMAX_DELAY);
                xStreamBufferReset(logStream);
                logLinesDropped = 0;
                xSemaphoreGive(logMutex);

                logStreaming = true;
            }

            size_t len = xStreamBufferReceive(logStream, chunk, sizeof(chunk), pdMS_TO_TICKS(250));
            bool alive = client->connected();

            if (alive && len > 0) {
                alive = client->write((uint8_t*) chunk, len) == len;
            }

            if (!alive) {
                logStreaming = false;
                delete client;
                client = NULL;
            }
        }
    }

    void Webserver::viewLog(void) {
        // Minified log viewer: streams /log via fetch(), renders ANSI colors
        static const char* page =
            "<!DOCTYPE html><html><head><meta charset=utf-8>"
            "<meta name=viewport content='width=device-width,initial-scale=1'><title>WiC64 Log</title><style>"
            "body{margin:0;font-family:sans-serif;background:#1e1e1e;color:#ddd;display:flex;flex-direction:column;height:100vh}"
            "#b{padding:6px 8px;background:#333;display:flex;gap:8px;align-items:center;flex-wrap:wrap}#b a{color:#9cf}"
            "#s{margin-left:auto;font-size:small}"
            "#l{flex:1;overflow:auto;margin:0;padding:6px 8px;font:12px/1.35 monospace;white-space:pre-wrap;word-break:break-all}"
            "</style></head><body><div id=b><a href='/'>&larr; Back</a><label>Loglevel <select id=v>"
            "<option value=''>(keep current)<option>NONE<option>ERROR<option>WARN<option>INFO<option>DEBUG<option>VERBOSE"
            "</select></label><button id=p>Pause</button><button id=c>Clear</button><span id=s></span></div><pre id=l></pre><script>"
            "var M=5000,C={30:'#888',31:'#f66',32:'#6d6',33:'#dd5',34:'#68f',35:'#d6d',36:'#5dd',37:'#fff'},"
            "$=i=>document.getElementById(i),L=$('l'),S=$('s'),P=$('p'),k,p=0,h=[],c,t;"
            "function r(x){var d=document.createElement('div'),w=x.split(/\\x1b\\[([0-9;]*)m/),i,s;"
            "for(i=0;i<w.length;i++)if(i%2)w[i].split(';').forEach(n=>{n=+n;if(!n)c=0;else if(C[n])c=C[n]});"
            "else if(w[i]){s=document.createElement('span');s.textContent=w[i];if(c)s.style.color=c;d.appendChild(s)}return d}"
            "function a(x){if(p){h.push(...x);return}var b=L.scrollTop+L.clientHeight>=L.scrollHeight-20;"
            "x.forEach(l=>L.appendChild(r(l)));while(L.childNodes.length>M)L.removeChild(L.firstChild);if(b)L.scrollTop=L.scrollHeight}"
            "async function o(v){clearTimeout(t);k&&k.abort();var g=k=new AbortController();S.textContent='connecting...';"
            "try{var q=await fetch('/log'+(v?'?level='+v:''),{signal:g.signal,cache:'no-store'});if(!q.ok)throw Error(await q.text());"
            "S.textContent='connected';var R=q.body.getReader(),D=new TextDecoder(),e='',z,y;"
            "while(!(z=await R.read()).done){e+=D.decode(z.value,{stream:true});y=e.split('\\n');e=y.pop();a(y)}"
            "S.textContent='disconnected, retrying...'}catch(x){if(g.signal.aborted)return;"
            "S.textContent='disconnected ('+x.message+'), retrying...'}if(k==g)t=setTimeout(o,2000)}"
            "$('v').onchange=e=>o(e.target.value);"
            "P.onclick=()=>{p=!p;P.textContent=p?'Resume':'Pause';if(!p){var x=h;h=[];a(x)}};"
            "$('c').onclick=()=>{L.textContent='';h=[]};o()"
            "</script>";

        webserver->arduinoWebserver()->send(200, "text/html", page);
    }

    const String& Webserver::footer() {
        static const String footer = "</body></html>";
        return footer;
    }

    void Webserver::disconnectTask(void*) {
        vTaskDelay(pdMS_TO_TICKS(1000));
        connection->disconnect();
        vTaskDelete(NULL);
    }

    void Webserver::factoryResetTask(void*) {
        vTaskDelay(pdMS_TO_TICKS(1000));
        settings->reset();
        connection->remove();
        esp_restart();
        vTaskDelete(NULL);
    }
}
