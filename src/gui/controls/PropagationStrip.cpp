#include "PropagationStrip.h"
#include "../util/HorizonPalette.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <memory>
#include <wx/dcbuffer.h>
#include <wx/graphics.h>
#include <wx/intl.h>
#include <wx/timer.h>
#if wxUSE_WEBREQUEST && wxUSE_XML
#define HORIZON_PROP_WX 1
#elif defined(HORIZON_HTTP_CURL) && wxUSE_XML
// Pi 500 patch: Debian 12's wxWidgets 3.2.2 is built without wxWebRequest, so
// the HamQSL fetch goes through libcurl on a worker thread instead. Reading
// and drawing the data are the author's code, unchanged.
#define HORIZON_PROP_CURL 1
#endif
#if defined(HORIZON_PROP_WX) || defined(HORIZON_PROP_CURL)
#define HORIZON_PROP_FETCH 1
#include <wx/mstream.h>
#include <wx/xml/xml.h>
#endif
#if defined(HORIZON_PROP_WX)
#include <wx/webrequest.h>
#endif
#if defined(HORIZON_PROP_CURL)
#include <chrono>
#include <future>
#include <stdexcept>
#include <string>
#include <thread>
#include <curl/curl.h>
#endif

namespace
{
constexpr int HourMs = 60 * 60 * 1000;
constexpr double Pi = std::numbers::pi;
constexpr int Unknown = -1;
constexpr int MaxPayload = 64 * 1024;
// Pi 500 patch: unused when wxWidgets lacks wxWebRequest (Debian 12's 3.2.2).
[[maybe_unused]] const char* BandNames[] = {"80m-40m", "30m-20m", "17m-15m", "12m-10m"};
const char* LowBands[] = {"80m", "30m", "17m", "12m"};
const char* HighBands[] = {"40m", "20m", "15m", "10m"};

class PropagationStrip final : public wxPanel
{
public:
    explicit PropagationStrip(wxWindow* parent)
        : wxPanel(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE)
    {
        SetName("main.propagation");
        SetMinSize(FromDIP(wxSize(0, 43)));
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        SetBackgroundColour(HorizonPalette::Banner);
        Bind(wxEVT_PAINT, &PropagationStrip::Paint, this);
        Bind(wxEVT_SIZE, [this](wxSizeEvent& event) { Refresh(false); event.Skip(); });
        UpdateDescription();
#if defined(HORIZON_PROP_WX)
        Bind(wxEVT_TIMER, [this](wxTimerEvent&) { Poll(); }, timer_.GetId());
        Bind(wxEVT_WEBREQUEST_STATE, &PropagationStrip::OnRequest, this);
        timer_.Start(HourMs);
        CallAfter([this] { Poll(); });
#elif defined(HORIZON_PROP_CURL)
        curl_global_init(CURL_GLOBAL_DEFAULT); // main thread, before any worker
        Bind(wxEVT_TIMER, [this](wxTimerEvent&) { Poll(); }, timer_.GetId());
        Bind(wxEVT_TIMER, [this](wxTimerEvent&) { Collect(); }, collect_.GetId());
        timer_.Start(HourMs);
        CallAfter([this] { Poll(); });
#endif
    }

    ~PropagationStrip() override
    {
#if defined(HORIZON_PROP_WX)
        if (request_.IsOk() && request_.GetState() == wxWebRequest::State_Active) request_.Cancel();
#endif
    }

private:
    std::array<int, 3> indices_{Unknown, Unknown, Unknown};
    std::array<std::array<int, 2>, 4> bands_{{
        {Unknown, Unknown}, {Unknown, Unknown}, {Unknown, Unknown}, {Unknown, Unknown}
    }};
    wxString observed_;
    bool unavailable_ = true;

    static wxString Value(int value)
    {
        return value == Unknown ? wxString(wxS("—")) : wxString::Format("%d", value);
    }

    void UpdateDescription()
    {
        const wxString description = wxString::Format("SFI %s  K %s  A %s",
            Value(indices_[0]), Value(indices_[1]), Value(indices_[2]));
        SetLabel(description);
        wxString details = description + "\n" + _("Source: HamQSL (N0NBH)");
        if (!observed_.empty()) details += "\n" + observed_;
        if (unavailable_) details += "\n" + _("Latest update unavailable");
        SetToolTip(details);
        Refresh(false);
    }

#if defined(HORIZON_PROP_WX)
    wxTimer timer_{this};
    wxWebRequest request_;

    void Poll()
    {
        if (request_.IsOk() && request_.GetState() == wxWebRequest::State_Active) return;
        request_ = wxWebSession::GetDefault().CreateRequest(this, "https://www.hamqsl.com/solarxml.php");
        if (!request_.IsOk()) return;
        request_.SetHeader("Accept", "text/xml");
        request_.SetHeader("User-Agent", "HorizonFREEDV/1.0");
        request_.SetStorage(wxWebRequest::Storage_Memory);
        request_.Start();
    }

    void OnRequest(wxWebRequestEvent& event)
    {
        switch (event.GetState())
        {
            case wxWebRequest::State_Completed:
                unavailable_ = event.GetResponse().GetStatus() != 200 || !Read(event.GetResponse().AsString());
                break;
            case wxWebRequest::State_Failed:
            case wxWebRequest::State_Cancelled:
            case wxWebRequest::State_Unauthorized:
                unavailable_ = true;
                break;
            default:
                return;
        }
        UpdateDescription();
    }
#endif // HORIZON_PROP_WX

#if defined(HORIZON_PROP_CURL)
    wxTimer timer_{this};    // hourly, as the wxWebRequest version
    wxTimer collect_{this};  // checks the worker's result
    std::future<std::string> pending_;

    static size_t Write(char* chunk, size_t size, size_t count, void* target)
    {
        auto* body = static_cast<std::string*>(target);
        const size_t bytes = size * count;
        if (body->size() + bytes > size_t(MaxPayload))
            return 0; // over the limit: abort
        body->append(chunk, bytes);
        return bytes;
    }

    // Worker thread: HTTPS only, IPv4 only (the Pi 500's router stalls paired
    // IPv4+IPv6 DNS lookups; it has no IPv6), no redirects, 200 or nothing.
    static std::string Fetch()
    {
        std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> curl(curl_easy_init(), curl_easy_cleanup);
        if (!curl) throw std::runtime_error("http init");
        std::string body;
        curl_slist* headers = curl_slist_append(nullptr, "Accept: text/xml");
        std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> headerList(headers, curl_slist_free_all);
        curl_easy_setopt(curl.get(), CURLOPT_URL, "https://www.hamqsl.com/solarxml.php");
#if LIBCURL_VERSION_NUM >= 0x075500
        curl_easy_setopt(curl.get(), CURLOPT_PROTOCOLS_STR, "https");
#else
        curl_easy_setopt(curl.get(), CURLOPT_PROTOCOLS, long(CURLPROTO_HTTPS));
#endif
        curl_easy_setopt(curl.get(), CURLOPT_IPRESOLVE, long(CURL_IPRESOLVE_V4));
        curl_easy_setopt(curl.get(), CURLOPT_FOLLOWLOCATION, 0L);
        curl_easy_setopt(curl.get(), CURLOPT_CONNECTTIMEOUT_MS, 10000L);
        curl_easy_setopt(curl.get(), CURLOPT_TIMEOUT_MS, 20000L);
        curl_easy_setopt(curl.get(), CURLOPT_NOSIGNAL, 1L);
        curl_easy_setopt(curl.get(), CURLOPT_USERAGENT, "HorizonFREEDV/1.0");
        curl_easy_setopt(curl.get(), CURLOPT_HTTPHEADER, headers);
        curl_easy_setopt(curl.get(), CURLOPT_WRITEFUNCTION, &PropagationStrip::Write);
        curl_easy_setopt(curl.get(), CURLOPT_WRITEDATA, &body);
        if (curl_easy_perform(curl.get()) != CURLE_OK) throw std::runtime_error("http request");
        long status = 0;
        curl_easy_getinfo(curl.get(), CURLINFO_RESPONSE_CODE, &status);
        if (status != 200) throw std::runtime_error("http status");
        return body;
    }

    void Poll()
    {
        if (pending_.valid()) return; // one fetch at a time
        std::promise<std::string> promise;
        pending_ = promise.get_future();
        try
        {
            std::thread([promise = std::move(promise)]() mutable {
                try { promise.set_value(Fetch()); }
                catch (...) { promise.set_exception(std::current_exception()); }
            }).detach();
            collect_.Start(250);
        }
        catch (...)
        {
            pending_ = {};
            unavailable_ = true;
            UpdateDescription();
        }
    }

    void Collect()
    {
        if (!pending_.valid() || pending_.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
            return;
        collect_.Stop();
        try
        {
            const std::string body = pending_.get();
            wxString xml = wxString::FromUTF8(body.data(), body.size());
            if (xml.empty() && !body.empty())
                xml = wxString(body.data(), wxConvISO8859_1, body.size());
            unavailable_ = !Read(xml);
        }
        catch (...)
        {
            pending_ = {};
            unavailable_ = true;
        }
        UpdateDescription();
    }
#endif // HORIZON_PROP_CURL

#if defined(HORIZON_PROP_FETCH)
    bool Read(const wxString& xml)
    {
        const auto utf8 = xml.ToUTF8();
        if (!utf8.length() || utf8.length() > MaxPayload ||
            xml.Contains("<!DOCTYPE") || xml.Contains("<!ENTITY"))
            return false;

        wxMemoryInputStream input(utf8.data(), utf8.length());
        wxXmlDocument document;
        if (!document.Load(input)) return false;
        const auto child = [](const wxXmlNode* node, const wxString& name) -> const wxXmlNode* {
            if (!node) return nullptr;
            for (auto item = node->GetChildren(); item; item = item->GetNext())
                if (item->GetType() == wxXML_ELEMENT_NODE && item->GetName() == name) return item;
            return nullptr;
        };
        const auto* solar = child(document.GetRoot(), "solardata");
        const auto* stamp = child(solar, "updated");
        if (!stamp || stamp->GetNodeContent().Trim().empty()) return false;
        const auto index = [&](const char* name, long minimum, long maximum) {
            const auto* node = child(solar, name);
            long value;
            return node && node->GetNodeContent().Trim().Trim(false).ToLong(&value) &&
                value >= minimum && value <= maximum ? int(value) : Unknown;
        };
        const std::array values{index("solarflux", 50, 500), index("kindex", 0, 9), index("aindex", 0, 400)};
        decltype(bands_) conditions;
        for (auto& band : conditions) band.fill(Unknown);
        const auto* list = child(solar, "calculatedconditions");
        if (list)
        {
            for (auto node = list->GetChildren(); node; node = node->GetNext())
            {
                if (node->GetName() != "band") continue;
                const auto band = node->GetAttribute("name");
                const auto time = node->GetAttribute("time");
                const auto level = node->GetNodeContent().Trim().Trim(false);
                if (time != "day" && time != "night") continue;
                for (size_t i = 0; i < conditions.size(); ++i)
                {
                    if (band != BandNames[i]) continue;
                    conditions[i][time == "night"] =
                        level == "Good" ? 2 : level == "Fair" ? 1 : level == "Poor" ? 0 : Unknown;
                }
            }
        }

        const bool known = std::any_of(values.begin(), values.end(), [](int v) { return v != Unknown; }) ||
            std::any_of(conditions.begin(), conditions.end(), [](const auto& p) { return p[0] != Unknown || p[1] != Unknown; });
        if (!known) return false;
        indices_ = values;
        bands_ = conditions;
        observed_ = stamp->GetNodeContent().Trim().Trim(false).Left(48);
        return true;
    }
#endif

    void Paint(wxPaintEvent&)
    {
        using namespace HorizonPalette;
        wxAutoBufferedPaintDC dc(this);
        dc.SetBackground(wxBrush(Banner));
        dc.Clear();
        std::unique_ptr<wxGraphicsContext> g(wxGraphicsContext::Create(dc));
        if (!g) return;

        const double dpi = FromDIP(96) / 96.0;
        const double width = GetClientSize().x / dpi;
        const double height = GetClientSize().y / dpi;
        if (width < 110 || height <= 2) return;

        constexpr double designHeight = 43;
        constexpr double indicesWidth = 3 * 57;
        constexpr double fullWidth = 4 * 98 + indicesWidth;
        const bool showBands = width >= fullWidth;
        const double vertical = (height - 2) / designHeight;
        const double horizontal = std::min(vertical, width / (showBands ? fullWidth : indicesWidth));
        g->Translate(0, dpi);
        g->Scale(dpi * horizontal, dpi * vertical);
        const auto font = wxFontInfo(8).Bold();
        const auto label = [&](const wxString& text, double x, double y, const wxColour& colour) {
            g->SetFont(wxFont(font), colour);
            double w, h;
            g->GetTextExtent(text, &w, &h);
            g->DrawText(text, x - w/2, y);
        };
        if (width < indicesWidth)
        {
            label(GetLabel(), width / (2 * horizontal), 15, unavailable_ ? Muted : Text);
            return;
        }

        const std::array<wxColour, 3> palette{wxColour("#FA8469"), Waiting, Selected};
        const auto gauge = [&](double x, double y, double value, bool ascending) {
            constexpr double radius = 15;
            for (int zone = 0; zone < 3; ++zone)
            {
                auto path = g->CreatePath();
                for (int step = 0; step <= 8; ++step)
                {
                    const double angle = Pi * (1 - (zone + step / 8.0) / 3);
                    const double px = x + radius * std::cos(angle), py = y - radius * std::sin(angle);
                    if (step == 0) path.MoveToPoint(px, py);
                    else path.AddLineToPoint(px, py);
                }
                const auto colour = value < 0 ? Border : palette[ascending ? zone : 2-zone];
                g->SetPen(wxPen(colour, 3));
                g->StrokePath(path);
            }
            if (value >= 0)
            {
                const double angle = Pi * (1 - std::clamp(value, 0.0, 1.0));
                g->SetPen(wxPen(unavailable_ ? Muted : Text, 1));
                g->StrokeLine(x, y, x + 12 * std::cos(angle), y - 12 * std::sin(angle));
            }
        };
        const auto tile = [&](double x, double w) {
            g->SetPen(wxPen(Border, 1));
            g->SetBrush(wxBrush(Card));
            g->DrawRoundedRectangle(x+0.5, 1.5, w-1, 40, 5);
        };
        double x = 0;
        if (showBands)
        {
            for (size_t i = 0; i < bands_.size(); ++i, x += 98)
            {
                tile(x, 94);
                gauge(x+19, 26, bands_[i][0] * 0.34 + 0.16, true);
                gauge(x+75, 26, bands_[i][1] * 0.34 + 0.16, true);
                label(wxString::FromAscii(LowBands[i]), x+47, 6, Text);
                label(wxString::FromAscii(HighBands[i]), x+47, 17, Text);
                label(_("Day"), x+19, 29, Muted);
                label(_("Night"), x+75, 29, Muted);
            }
        }

        const char* names[] = {"SFI", "K", "A"};
        const double ratios[] = {(indices_[0] - 50.0) / 200, indices_[1] / 9.0, indices_[2] / 40.0};
        for (size_t i = 0; i < indices_.size(); ++i, x += 57)
        {
            tile(x, 53);
            gauge(x+26.5, 26, indices_[i] == Unknown ? -1 : ratios[i], i == 0);
            label(wxString::Format("%s %s", wxString::FromAscii(names[i]), Value(indices_[i])),
                x+26.5, 29, unavailable_ ? Muted : Text);
        }
    }
};
}

wxPanel* CreatePropagationStrip(wxWindow* parent)
{
    return new PropagationStrip(parent);
}
