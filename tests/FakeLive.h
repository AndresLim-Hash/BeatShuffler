#pragma once

#include <juce_core/juce_core.h>
#include "link/MasterLink.h"
#include <cstring>

/** Un MASTER LINK simulado, con los mismos mensajes OSC que manda el dispositivo de Max for Live y contestando a las
    ordenes por la red local. Las pruebas usan otros puertos (MASTERLINK_FIRST_PORT): no hablan con un Live abierto. */
struct FakeLive
{
    struct Message
    {
        std::string address, types = ",", data;
        static void text (std::string& to, const std::string& t) { to += t; to.append (4 - t.size() % 4, '\0'); }
        void four (juce::uint32 v) { v = juce::ByteOrder::swapIfLittleEndian (v); data.append (reinterpret_cast<const char*> (&v), 4); }
        explicit Message (std::string a) : address (std::move (a)) { i (1).i (77); }
        Message& i (int v) { types += 'i'; four ((juce::uint32) v); return *this; }
        Message& f (float v) { types += 'f'; juce::uint32 u; std::memcpy (&u, &v, 4); four (u); return *this; }
        Message& s (const std::string& v) { types += 's'; text (data, v); return *this; }
        bool send (masterlink::Receiver& r) const { std::string m; text (m, address); text (m, types); m += data; return r.handle (m.data(), m.size()); }
    };

    masterlink::Receiver& link;
    juce::DatagramSocket socket;
    enum class Reply { ok, error, silence } reply = Reply::ok;
    int clips = 0, notes = 0, lastTicket = 0;
    juce::String clipName;
    double beats = 0.0;
    int groups = 0, groupSize = 0, refuseAt = 0;     // refuseAt: el clip (contando desde 1) que Live no acepta
    bool older = false;                 // un dispositivo que no sabe agrupar
    juce::StringArray arrived;           // los clips que han llegado, en orden

    explicit FakeLive (masterlink::Receiver& r) : link (r)
    {
        socket.bindToPort (0, "127.0.0.1");
        hello();
    }

    /** Sigue ahi (el receptor lo da por perdido a los 3 segundos) */
    void hello()
    {
        Message ("/ml/key").i (1).i (0).i (2741).s ("mayor").send (link);
        Message ("/ml/hello").i (socket.getBoundPort()).send (link);
    }

    void select (int kind, const juce::String& name, const juce::File& file, bool warped, double start, double end, double bpm)
    {
        Message ("/ml/clip").i (kind).s (name.toStdString()).s (file == juce::File() ? std::string() : file.getFullPathName().toStdString())
                            .i (warped ? 1 : 0).f ((float) start).f ((float) end).f ((float) bpm).f (0.0f).send (link);
    }

    void song (const std::string& name) { Message ("/ml/song").s (name).s ("").send (link); }

    /** Los localizadores del Arrangement */
    void locators (const std::vector<std::pair<double, std::string>>& list)
    {
        Message m ("/ml/sections");
        m.i (++revision).i (0).i ((int) list.size()).i (0);
        for (const auto& [beat, name] : list)
            m.f ((float) beat).s (name);
        m.send (link);
    }
    int revision = 0;

    /** La escena que suena, o -1 */
    void scene (int index, const std::string& name = "Estrofa") { Message ("/ml/scene").i (index).s (index < 0 ? "" : name).send (link); }
    /** La que esta lanzada y espera, o -1 */
    void next (int index, const std::string& name = {}, double beat = -1.0) { Message ("/ml/next").i (index).s (name).f ((float) beat).send (link); }
    void scenes (const std::vector<std::string>& names)
    {
        Message m ("/ml/sections");
        m.i (++revision).i (1).i ((int) names.size()).i (0);
        for (const auto& n : names)
            m.f (-1.0f).s (n);
        m.send (link);
    }

    /** Recoge las ordenes que han llegado y contesta. */
    void serve()
    {
        char b[8192];
        while (socket.waitUntilReady (true, 0) == 1)
        {
            const int n = socket.read (b, sizeof b, false);
            if (n <= 0)
                break;
            const std::string address (b);
            size_t p = (address.size() / 4 + 1) * 4;
            const std::string types (b + p);
            p += (types.size() / 4 + 1) * 4;
            const auto word = [&] (size_t at) { return (juce::uint32) juce::ByteOrder::bigEndianInt (b + at); };
            if (address == "/ml/do/group")
            {
                ++groups;
                groupSize = (int) word (p + 12);
                Message ("/ml/done").i ((int) word (p + 8)).i (older ? 0 : 1).s (older ? "Orden desconocida" : "").send (link);
                continue;
            }
            if (address != "/ml/do/clip")
                continue;

            const int ticket = (int) word (p + 8);
            if (ticket != lastTicket)
            {
                lastTicket = ticket;
                notes = 0;
            }
            const std::string name (b + p + 12);
            const size_t after = p + 12 + (name.size() / 4 + 1) * 4;
            const auto raw = word (after);
            float value;
            std::memcpy (&value, &raw, 4);
            beats = value;
            clipName = juce::String::fromUTF8 (name.c_str());
            notes += ((int) types.size() - 1 - 7) / 4;
            if (notes < (int) word (after + 4))
                continue;                       // faltan paquetes
            ++clips;
            arrived.add (clipName);
            const bool ok = reply == Reply::ok && clips != refuseAt;
            if (reply != Reply::silence)
                Message ("/ml/done").i (ticket).i (ok ? 1 : 0).s (ok ? "" : "No hay sitio").send (link);
        }
    }
};
