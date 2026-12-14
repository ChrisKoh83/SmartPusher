#include <MqttManager.h>
#include <PubSubClient.h>
#include <config.h>
#include <ArduinoJson.h>
#include <WiFi.h>
#include <SPIFFS.h>
#include <vector>
//#include "TinyMqtt.h"

// MqttBroker broker(PORT);
WiFiClient espClient;
PubSubClient client(espClient);

byte *buffer;
boolean Rflag = false;
int r_len;

// The getter for the instantiated singleton instance
MqttManager_ &MqttManager_::getInstance()
{
    static MqttManager_ instance;
    return instance;
}

// Initialize the global shared instance
MqttManager_ &MqttManager = MqttManager.getInstance();

void callback(char *topic, byte *payload, unsigned int length)
{
    payload[length] = '\0';
    String strTopic = String(topic);
    String strPayload = String((char *)payload);

    if (strTopic == SystemManager.getValue("mqttprefix") + String("/brightness"))
    {
        SystemManager.setBrightness(atoi(strPayload.c_str()));
    }
    if (strTopic == SystemManager.getValue("mqttprefix") + String("/button1/state"))
    {
        ButtonManager.setButtonState(0, atoi(strPayload.c_str()));
    }
    if (strTopic == SystemManager.getValue("mqttprefix") + String("/button2/state"))
    {
        ButtonManager.setButtonState(1, atoi(strPayload.c_str()));
    }
    if (strTopic == SystemManager.getValue("mqttprefix") + String("/button3/state"))
    {
        ButtonManager.setButtonState(2, atoi(strPayload.c_str()));
    }
    if (strTopic == SystemManager.getValue("mqttprefix") + String("/button4/state"))
    {
        ButtonManager.setButtonState(3, atoi(strPayload.c_str()));
    }
    if (strTopic == SystemManager.getValue("mqttprefix") + String("/button5/state"))
    {
        ButtonManager.setButtonState(4, atoi(strPayload.c_str()));
    }
    if (strTopic == SystemManager.getValue("mqttprefix") + String("/button6/state"))
    {
        ButtonManager.setButtonState(5, atoi(strPayload.c_str()));
    }
    if (strTopic == SystemManager.getValue("mqttprefix") + String("/button7/state"))
    {
        ButtonManager.setButtonState(6, atoi(strPayload.c_str()));
    }
    if (strTopic == SystemManager.getValue("mqttprefix") + String("/button8/state"))
    {
        ButtonManager.setButtonState(7, atoi(strPayload.c_str()));
    }
    // LED-Zustand zurueckmelden (retained) fuer die select-Entities in HA
    {
        String base = SystemManager.getValue("mqttprefix") + String("/button");
        if (strTopic.startsWith(base) && strTopic.endsWith("/state"))
        {
            String n = strTopic.substring(base.length(), strTopic.length() - 6);
            String st = base + n + "/led_state";
            client.publish(st.c_str(), strPayload.c_str(), true);
        }
    }
    if (strTopic == SystemManager.getValue("mqttprefix") + String("/message"))
    {
        SystemManager.ShowMessage(strPayload);
    }
        if (strTopic == SystemManager.getValue("mqttprefix") + String("/image"))
    {
        SystemManager.ShowImage(strPayload);
        // State fuer die select-Entity (retained, damit HA nach Neustart weiss was lief)
        String st = SystemManager.getValue("mqttprefix") + String("/image/state");
        client.publish(st.c_str(), strPayload.c_str(), true);
    }
    // Button-Beschriftungen: <prefix>/button<N>/label  (Payload = Text)
    {
        String base = SystemManager.getValue("mqttprefix") + String("/button");
        if (strTopic.startsWith(base) && strTopic.endsWith("/label"))
        {
            String n = strTopic.substring(base.length(), strTopic.length() - 6);
            int idx = n.toInt() - 1;
            if (idx >= 0 && idx < 8)
            {
                SystemManager.setButtonLabel(idx, strPayload);
                String st = base + n + "/label_state";
                client.publish(st.c_str(), strPayload.c_str(), true);
            }
        }
    }
    // Timer: Payload "SS" | "MM:SS" | "HH:MM:SS" (0 oder /timer/cancel stoppt)
    if (strTopic == SystemManager.getValue("mqttprefix") + String("/timer"))
    {
        int parts[3] = {0, 0, 0};
        int idx = 2;
        String s = strPayload;
        while (s.length() && idx >= 0)
        {
            int c = s.lastIndexOf(':');
            String p = (c < 0) ? s : s.substring(c + 1);
            parts[idx--] = p.toInt();
            if (c < 0)
                break;
            s = s.substring(0, c);
        }
        uint32_t secs = (uint32_t)parts[0] * 3600UL + (uint32_t)parts[1] * 60UL + (uint32_t)parts[2];
        if (secs > 0)
            SystemManager.startTimer(secs);
        else
            SystemManager.stopTimer();
    }
    if (strTopic == SystemManager.getValue("mqttprefix") + String("/timer/cancel"))
    {
        SystemManager.stopTimer();
    }
    // Uhrzeit per MQTT setzen: Payload = Unix-Epoch in Sekunden.
    // Noetig, weil im IoT-VLAN kein NTP erreichbar ist.
    if (strTopic == SystemManager.getValue("mqttprefix") + String("/time"))
    {
        time_t epoch = (time_t)strtoul(strPayload.c_str(), nullptr, 10);
        if (epoch > 1600000000) // Plausibilitaet: nach September 2020
        {
            struct timeval tv;
            tv.tv_sec = epoch;
            tv.tv_usec = 0;
            settimeofday(&tv, nullptr);
        }
    }
}

// Verweis auf die Versionskonstante aus SystemManager.cpp
extern const char *VERSION;

// Eindeutige Knoten-ID aus der MAC-Adresse ("AA:BB:CC:DD:EE:FF" -> "smartpusher_aabbccddeeff")
static String discoveryNodeId()
{
    String mac = WiFi.macAddress();
    mac.replace(":", "");
    mac.toLowerCase();
    return "smartpusher_" + mac;
}

// Geraete-Block, den jedes Discovery-Payload braucht
static void addDeviceInfo(JsonObject dev, const String &node)
{
    dev["identifiers"][0] = node;
    dev["name"] = "SmartPusher";
    dev["manufacturer"] = "Blueforcer";
    dev["model"] = "SmartPusher (ESP32)";
    dev["sw_version"] = VERSION;
}

/*
 * Home-Assistant-Auto-Discovery für die Tasten-Events.
 * Pro Taste drei Geraete-Trigger (click / double_click / long_click).
 * Discovery-Topic: homeassistant/device_automation/<node>/<b>_<event>/config
 * Die Kombination aus type und subtype muss pro Geraet eindeutig sein.
 */
void MqttManager_::publishDiscovery()
{
    const char *events[3] = {"click", "double_click", "long_click"};
    const char *types[3] = {"button_short_press", "button_double_press", "button_long_press"};

    String node = discoveryNodeId();
    String prefix = SystemManager.getValue("mqttprefix");

    StaticJsonDocument<640> doc;
    char buf[640];

    for (uint8_t b = 1; b <= 8; b++)
    {
        for (uint8_t e = 0; e < 3; e++)
        {
            doc.clear();
            doc["automation_type"] = "trigger";
            doc["type"] = types[e];
            doc["subtype"] = "button_" + String(b);
            doc["payload"] = "true";
            String srcTopic = prefix + "/button" + String(b) + "/" + events[e];
            doc["topic"] = srcTopic;

            JsonObject dev = doc.createNestedObject("device");
            addDeviceInfo(dev, node);

            size_t len = serializeJson(doc, buf, sizeof(buf));
            String cfgTopic = "homeassistant/device_automation/" + node + "/button" + String(b) + "_" + events[e] + "/config";
            client.publish(cfgTopic.c_str(), (const uint8_t *)buf, len, true);
        }
    }

    // --- Event-Entities: eine pro Taste, sichtbar auf der HA-Geraeteseite ---
    const char *eventTypes[4] = {"click", "double_click", "long_click", "push"};
    for (uint8_t b = 1; b <= 8; b++)
    {
        doc.clear();
        doc["name"] = "Taste " + String(b);
        doc["unique_id"] = node + "_button" + String(b);
        doc["state_topic"] = prefix + "/button" + String(b) + "/event";
        doc["icon"] = "mdi:gesture-tap-button";
        JsonArray ets = doc.createNestedArray("event_types");
        for (uint8_t t = 0; t < 4; t++)
        {
            ets.add(eventTypes[t]);
        }
        JsonObject dev = doc.createNestedObject("device");
        addDeviceInfo(dev, node);

        size_t len = serializeJson(doc, buf, sizeof(buf));
        String cfgTopic = "homeassistant/event/" + node + "/button" + String(b) + "/config";
        client.publish(cfgTopic.c_str(), (const uint8_t *)buf, len, true);
    }

    // --- notify-Entity: HA-Aktion notify.send_message -> <prefix>/message ---
    doc.clear();
    doc["name"] = "OLED Nachricht";
    doc["unique_id"] = node + "_notify";
    doc["command_topic"] = prefix + "/message";
    JsonObject ndev = doc.createNestedObject("device");
    addDeviceInfo(ndev, node);
    {
        size_t len = serializeJson(doc, buf, sizeof(buf));
        String cfgTopic = "homeassistant/notify/" + node + "/oled_message/config";
        client.publish(cfgTopic.c_str(), (const uint8_t *)buf, len, true);
    }

    // --- select-Entity: auf dem Geraet vorhandene OLED-Bilder ---
    if (SPIFFS.begin(false))
    {
        std::vector<String> imgs;
        File root = SPIFFS.open("/");
        if (root)
        {
            File f = root.openNextFile();
            while (f && imgs.size() < 24)
            {
                String nm = String(f.name());
                if (nm.startsWith("/"))
                    nm = nm.substring(1);
                if (nm.endsWith(".bin"))
                {
                    f.close();  // close before reusing
                    imgs.push_back(nm.substring(0, nm.length() - 4));
                    f = root.openNextFile();
                    continue;
                }
                f.close();
                f = root.openNextFile();
            }
            if (f)
                f.close();
            root.close();
        }

        if (!imgs.empty())
        {
            StaticJsonDocument<1024> sdoc;
            char sbuf[1024];
            sdoc["name"] = "OLED Bild";
            sdoc["unique_id"] = node + "_image";
            sdoc["command_topic"] = prefix + "/image";
            sdoc["state_topic"] = prefix + "/image/state";
            JsonArray opts = sdoc.createNestedArray("options");
            for (size_t i = 0; i < imgs.size(); i++)
            {
                opts.add(imgs[i]);
            }
            JsonObject dev = sdoc.createNestedObject("device");
            addDeviceInfo(dev, node);
            size_t len = serializeJson(sdoc, sbuf, sizeof(sbuf));
            String cfgTopic = "homeassistant/select/" + node + "/oled_image/config";
            client.publish(cfgTopic.c_str(), (const uint8_t *)sbuf, len, true);
        }
    }

    // --- 8 select-Entities fuer die LED-Ringe (0=off, 1=on, 2=fade) ---
    for (uint8_t b = 1; b <= 8; b++)
    {
        StaticJsonDocument<1024> ldoc;
        char lbuf[1024];
        ldoc["name"] = "LED Taste " + String(b);
        ldoc["unique_id"] = node + "_led" + String(b);
        ldoc["command_topic"] = prefix + "/button" + String(b) + "/state";
        ldoc["state_topic"] = prefix + "/button" + String(b) + "/led_state";
        ldoc["command_template"] = "{% if value == 'on' %}1{% elif value == 'fade' %}2{% else %}0{% endif %}";
        ldoc["value_template"] = "{% if value == '0' %}off{% elif value == '1' %}on{% elif value == '2' %}fade{% else %}{{ value }}{% endif %}";
        JsonArray lopts = ldoc.createNestedArray("options");
        lopts.add("off");
        lopts.add("on");
        lopts.add("fade");
        JsonObject ldev = ldoc.createNestedObject("device");
        addDeviceInfo(ldev, node);
        size_t len = serializeJson(ldoc, lbuf, sizeof(lbuf));
        String cfgTopic = "homeassistant/select/" + node + "/led" + String(b) + "/config";
        client.publish(cfgTopic.c_str(), (const uint8_t *)lbuf, len, true);
    }

    // --- 8 text-Entities: Beschriftung pro Taste (Long-Click zeigt sie an) ---
    for (uint8_t b = 1; b <= 8; b++)
    {
        StaticJsonDocument<1024> tdoc;
        char tbuf[1024];
        tdoc["name"] = "Beschriftung Taste " + String(b);
        tdoc["unique_id"] = node + "_label" + String(b);
        tdoc["command_topic"] = prefix + "/button" + String(b) + "/label";
        tdoc["state_topic"] = prefix + "/button" + String(b) + "/label_state";
        tdoc["min"] = 0;
        tdoc["max"] = 31;
        tdoc["mode"] = "text";
        JsonObject tdev = tdoc.createNestedObject("device");
        addDeviceInfo(tdev, node);
        size_t len = serializeJson(tdoc, tbuf, sizeof(tbuf));
        String cfgTopic = "homeassistant/text/" + node + "/label" + String(b) + "/config";
        client.publish(cfgTopic.c_str(), (const uint8_t *)tbuf, len, true);
    }

    // --- Timer: text-Entity (Eingabe) + button (Stopp) ---
    {
        StaticJsonDocument<1024> mdoc;
        char mbuf[1024];
        mdoc["name"] = "Timer";
        mdoc["unique_id"] = node + "_timer";
        mdoc["command_topic"] = prefix + "/timer";
        mdoc["state_topic"] = prefix + "/timer/state";
        mdoc["min"] = 0;
        mdoc["max"] = 8;
        mdoc["mode"] = "text";
        JsonObject mdev = mdoc.createNestedObject("device");
        addDeviceInfo(mdev, node);
        size_t len = serializeJson(mdoc, mbuf, sizeof(mbuf));
        String cfgTopic = "homeassistant/text/" + node + "/timer/config";
        client.publish(cfgTopic.c_str(), (const uint8_t *)mbuf, len, true);

        StaticJsonDocument<512> bdoc;
        char bbuf[512];
        bdoc["name"] = "Timer stoppen";
        bdoc["unique_id"] = node + "_timer_stop";
        bdoc["command_topic"] = prefix + "/timer/cancel";
        bdoc["payload_press"] = "1";
        JsonObject bdev = bdoc.createNestedObject("device");
        addDeviceInfo(bdev, node);
        len = serializeJson(bdoc, bbuf, sizeof(bbuf));
        cfgTopic = "homeassistant/button/" + node + "/timer_stop/config";
        client.publish(cfgTopic.c_str(), (const uint8_t *)bbuf, len, true);
    }

    Serial.println("HA discovery published");
}

long lastReconnectAttempt = 0;

boolean reconnect()
{
    if (client.connect(SystemManager.getValue("mqttprefix"), SystemManager.getValue("mqttuser"), SystemManager.getValue("mqttpwd")))
    {
        client.subscribe((SystemManager.getValue("mqttprefix") + String("/brightness")).c_str());
        client.subscribe((SystemManager.getValue("mqttprefix") + String("/button1/state")).c_str());
        client.subscribe((SystemManager.getValue("mqttprefix") + String("/button2/state")).c_str());
        client.subscribe((SystemManager.getValue("mqttprefix") + String("/button3/state")).c_str());
        client.subscribe((SystemManager.getValue("mqttprefix") + String("/button4/state")).c_str());
        client.subscribe((SystemManager.getValue("mqttprefix") + String("/button5/state")).c_str());
        client.subscribe((SystemManager.getValue("mqttprefix") + String("/button6/state")).c_str());
        client.subscribe((SystemManager.getValue("mqttprefix") + String("/button7/state")).c_str());
        client.subscribe((SystemManager.getValue("mqttprefix") + String("/button8/state")).c_str());
        client.subscribe((SystemManager.getValue("mqttprefix") + String("/message")).c_str());
         client.subscribe((SystemManager.getValue("mqttprefix") + String("/image")).c_str());
        client.subscribe((SystemManager.getValue("mqttprefix") + String("/time")).c_str());
        client.subscribe((SystemManager.getValue("mqttprefix") + String("/timer")).c_str());
        client.subscribe((SystemManager.getValue("mqttprefix") + String("/timer/cancel")).c_str());
        for (int i = 1; i < 9; i++)
        {
            client.subscribe((String(SystemManager.getValue("mqttprefix")) + "/button" + String(i) + "/label").c_str());
        }

        for (int i = 1; i < 9; i++)
        {
            MqttManager.publish(("button" + String(i) + "/click").c_str(), "false");
            MqttManager.publish(("button" + String(i) + "/double_click").c_str(), "false");
            MqttManager.publish(("button" + String(i) + "/long_click").c_str(), "false");
            MqttManager.publish(("button" + String(i) + "/push").c_str(), "false");
        }

        // aktuellen LED-Zustand retained melden, damit die select-Entities stimmen
        for (uint8_t b = 0; b < 8; b++)
        {
            String st = SystemManager.getValue("mqttprefix") + String("/button") + String(b + 1) + "/led_state";
            char v[4];
            itoa(ButtonManager.getButtonState(b), v, 10);
            client.publish(st.c_str(), v, true);
        }

        // gespeicherte Beschriftungen retained melden
        for (uint8_t b = 0; b < 8; b++)
        {
            String st = SystemManager.getValue("mqttprefix") + String("/button") + String(b + 1) + "/label_state";
            client.publish(st.c_str(), SystemManager.getButtonLabel(b), true);
        }

        Serial.println("MQTT Connected");
        MqttManager.publishDiscovery();
    }

    return client.connected();
}

void MqttManager_::setup()
{
    uint16_t port = SystemManager.getInt("mqttport");
    client.setServer(SystemManager.getValue("mqttbroker"), port);
    // Keepalive hoch, Socket-Timeout kurz: verhindert Abbrueche bei Lastspitzen
    client.setKeepAlive(60);
    client.setSocketTimeout(5);
    client.setCallback(callback);
    lastReconnectAttempt = 0;
}

void MqttManager_::tick()
{
    // if (menuInternalBroker.isActive()) broker.loop();
    if (WiFi.isConnected())
    {
        if (!client.connected())
        {
            long now = millis();
            if (now - lastReconnectAttempt > 5000)
            {
                lastReconnectAttempt = now;
                Serial.println("Attempt to connect to MQTT");
                // Attempt to reconnect
                if (reconnect())
                {
                    lastReconnectAttempt = 0;
                }
            }
        }
        else
        {
            // Client connected
            client.loop();
        }
    }
}

void MqttManager_::publish(const char *topic, const char *payload)
{
    char result[100];
    strcpy(result, SystemManager.getValue("mqttprefix"));
    strcat(result, "/");
    strcat(result, topic);
    client.publish(result, payload);
}