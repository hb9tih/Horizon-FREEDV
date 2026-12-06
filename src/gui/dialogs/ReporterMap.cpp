#include "ReporterMap.h"
#include "../util/HorizonPalette.h"
#include "../util/GridSquare.h"
#include <algorithm>
#include <array>
#include <numbers>
#include <cmath>
#include <locale>
#include <sstream>
#include <wx/dcbuffer.h>
#include <wx/intl.h>
#include <wx/menu.h>
#include <wx/sizer.h>
#ifdef HORIZON_WEB_MAP
#include <wx/filesys.h>
#include <wx/filename.h>
#include <wx/stdpaths.h>
#include <wx/utils.h>
#include <wx/webview.h>
#include <wx/wfstream.h>
#include "util/logging/ulog.h"
#endif

namespace
{
#ifdef HORIZON_WEB_MAP
const wxString MapHost = "maps.horizonfreedv.local";
const wxString MapOrigin = "https://" + MapHost + "/";
const wxString MapPage = MapOrigin + "index.html";

class MapResources : public wxWebViewHandler
{
public:
    MapResources() : wxWebViewHandler("horizon-map") { SetVirtualHost(MapHost); }

    wxFSFile* GetFile(const wxString& uri) override
    {
        wxString name;
        if (!uri.StartsWith("horizon-map:", &name))
            return nullptr;
        wxString type;
        if (name == "index.html") type = "text/html";
        else if (name == "map.css" || name == "maplibre-gl.css") type = "text/css";
        else if (name == "map.js" || name == "maplibre-gl-csp.js" || name == "maplibre-gl-csp-worker.js")
            type = "application/javascript";
        else return nullptr;
        wxFileName file(wxStandardPaths::Get().GetExecutablePath());
        file.AppendDir("horizon-map");
        file.SetFullName(name);
        auto stream = new wxFileInputStream(file.GetFullPath());
        if (!stream->IsOk())
        {
            delete stream;
            return nullptr;
        }
        return new wxFSFile(stream, uri, type, wxEmptyString, wxDateTime());
    }
};
#endif

struct Shape
{
    char layer;
    std::vector<std::pair<double, double>> points;
};

using Coordinate = std::pair<double, double>;

std::optional<Coordinate> LocatorPoint(const wxString& grid)
{
    if (!GridSquare::IsValid(grid)) return std::nullopt;
    double lat, lon;
    GridSquare::ToLatLon(grid, lat, lon);
    if (std::abs(lat) > 90 || std::abs(lon) > 180) return std::nullopt;
    return Coordinate{lon, lat};
}

std::vector<Coordinate> GreatCircle(const wxString& origin, const wxString& destination)
{
    const auto start = LocatorPoint(origin), end = LocatorPoint(destination);
    if (!start || !end) return {};
    const auto [lon1, lat1] = *start;
    const auto [lon2, lat2] = *end;

    constexpr double radians = std::numbers::pi / 180.0;
    const auto unit = [](double lat, double lon) {
        lat *= radians;
        lon *= radians;
        return std::array{std::cos(lat) * std::cos(lon), std::cos(lat) * std::sin(lon), std::sin(lat)};
    };
    const auto a = unit(lat1, lon1), b = unit(lat2, lon2);
    const double dot = std::clamp(a[0]*b[0] + a[1]*b[1] + a[2]*b[2], -1.0, 1.0);
    std::array tangent{b[0] - dot*a[0], b[1] - dot*a[1], b[2] - dot*a[2]};
    double length = std::hypot(tangent[0], tangent[1], tangent[2]);
    if (length < 1e-10)
    {
        if (dot > 0) return {{lon1, lat1}, {lon1, lat1}};
        tangent = {-std::sin(lon1*radians), std::cos(lon1*radians), 0.0};
        length = 1;
    }
    const double angle = std::acos(dot);
    std::vector<Coordinate> result;
    constexpr int steps = 64;
    for (int i = 0; i <= steps; ++i)
    {
        const double t = angle * i / steps;
        const double cosT = std::cos(t), sinT = std::sin(t) / length;
        const double x = cosT*a[0] + sinT*tangent[0], y = cosT*a[1] + sinT*tangent[1];
        const double z = cosT*a[2] + sinT*tangent[2];
        double lon = i == steps ? lon2 : std::atan2(y, x) / radians;
        const double lat = i == steps ? lat2 : std::atan2(z, std::hypot(x, y)) / radians;
        if (!result.empty()) lon += 360 * std::round((result.back().first - lon) / 360);
        result.emplace_back(lon, lat);
    }
    return result;
}

[[maybe_unused]] void WriteCall(std::ostream& stream, const wxString& call)
{
    stream << '"';
    for (wxUniChar c : call)
    {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') || c == '/' || c == '-')
            stream << static_cast<char>(c.GetValue());
    }
    stream << '"';
}

const std::vector<Shape>& WorldShapes()
{
    static const auto shapes = [] {
        constexpr const char* data[] = {
#include "ReporterMapData.inc"
        };
        std::vector<Shape> shapes;
        for (auto line : data)
        {
            std::istringstream coords(line);
            coords.imbue(std::locale::classic());
            Shape shape;
            coords >> shape.layer;
            double lon, lat;
            char comma;
            while (coords >> lon >> comma >> lat)
                shape.points.emplace_back(lon, lat);
            if (shape.points.size() >= 2)
                shapes.push_back(std::move(shape));
        }
        return shapes;
    }();
    return shapes;
}
}

ReporterMap::ReporterMap(wxWindow* parent, std::function<void(const ReporterMapStation&)> select, View view)
    : wxPanel(parent), select_(std::move(select)), view_(view)
{
    SetName(view_ == View::Region ? "reporter.regionMap" : "reporter.stationMap");
    SetBackgroundStyle(wxBG_STYLE_PAINT);
    SetMinSize(FromDIP(wxSize(-1, 145)));
    SetToolTip(_("Scroll to zoom, drag to move, click a station to open its QRZ card."));
    Bind(wxEVT_PAINT, &ReporterMap::Paint, this);
    Bind(wxEVT_SIZE, [this](wxSizeEvent& e) {
        ClampCentre();
#ifdef HORIZON_WEB_MAP
        if (detailedView_)
            detailedView_->SetSize(GetClientRect());
#endif
        Refresh(false);
        e.Skip();
    });
    Bind(wxEVT_TIMER, [this](wxTimerEvent&) {
        StopDetailed(_("Detailed map unavailable. Showing the offline map."));
    }, detailLoadTimer_.GetId());
    Bind(wxEVT_MOUSEWHEEL, [this](wxMouseEvent& e) {
        if (e.GetWheelDelta() == 0)
            return;
        double oldX = ScaleX(), oldY = ScaleY();
        auto offset = e.GetPosition() - wxPoint(GetClientSize().x / 2, GetClientSize().y / 2);
        zoom_ = std::clamp(zoom_ * std::pow(1.35, double(e.GetWheelRotation()) / e.GetWheelDelta()), 1.0, view_ == View::Region ? 160.0 : 24.0);
        lon_ += offset.x * (1.0 / oldX - 1.0 / ScaleX());
        lat_ -= offset.y * (1.0 / oldY - 1.0 / ScaleY());
        ClampCentre();
        Refresh(false);
    });
    Bind(wxEVT_LEFT_DOWN, [this](wxMouseEvent& e) {
        down_ = last_ = e.GetPosition();
        dragging_ = false;
        if (!HasCapture()) CaptureMouse();
    });
    Bind(wxEVT_MOUSE_CAPTURE_LOST, [this](wxMouseCaptureLostEvent&) { dragging_ = false; });
    Bind(wxEVT_MOTION, [this](wxMouseEvent& e) {
        if (!HasCapture() || !e.LeftIsDown())
            return;
        auto pos = e.GetPosition();
        if (!dragging_ && std::abs(pos.x - down_.x) + std::abs(pos.y - down_.y) < FromDIP(4))
            return;
        dragging_ = true;
        lon_ -= (pos.x - last_.x) / ScaleX();
        lat_ += (pos.y - last_.y) / ScaleY();
        last_ = pos;
        ClampCentre();
        Refresh(false);
    });
    Bind(wxEVT_LEFT_UP, [this](wxMouseEvent& e) {
        if (!HasCapture())
            return;
        ReleaseMouse();
        if (dragging_)
            return;
        std::vector<ReporterMapStation> matches;
        auto radius = FromDIP(9);
        for (const auto& [point, idx] : visiblePins_)
        {
            auto delta = point - e.GetPosition();
            if (delta.x * delta.x + delta.y * delta.y <= radius * radius)
                matches.push_back(pins_[idx].station);
        }
        if (matches.size() == 1)
            select_(matches.front());
        else if (!matches.empty())
        {
            wxMenu menu;
            constexpr int first = 1000;
            for (size_t i = 0; i < matches.size(); ++i)
                menu.Append(first + int(i), wxString::Format("%s   %.4f MHz", matches[i].call, matches[i].frequency / 1e6));
            int selection = GetPopupMenuSelectionFromUser(menu, e.GetPosition());
            if (selection >= first)
                select_(matches.at(selection - first));
        }
    });
}

void ReporterMap::SetStations(std::vector<ReporterMapStation> stations)
{
    if (stations_ == stations)
        return;
    stations_ = std::move(stations);
    ++pinsRevision_;
    pins_.clear();
    for (const auto& station : stations_)
    {
        if (!GridSquare::IsValid(station.grid))
            continue;
        double lat, lon;
        GridSquare::ToLatLon(station.grid, lat, lon);
        if (std::abs(lon) <= 180 && std::abs(lat) <= 90)
            pins_.push_back({station, lat, lon});
    }
    visiblePins_.clear();
    SyncDetailed();
    Refresh(false);
}

void ReporterMap::SetSelected(const wxString& call, const wxString& grid,
    const wxString& home, const wxString& homeGrid)
{
    if (selected_ == call && selectedGrid_ == grid && home_ == home && homeGrid_ == homeGrid)
        return;
    selected_ = call;
    selectedGrid_ = grid;
    home_ = home;
    homeGrid_ = homeGrid;
    if (view_ == View::Region)
        region_ = LocatorPoint(selectedGrid_);
    else
        route_ = GreatCircle(homeGrid_, selectedGrid_);
    if (view_ != View::Stations)
        ResetView();
    else
    {
        SyncDetailed();
        Refresh(false);
    }
}

void ReporterMap::SetViewMode(View view)
{
    if (view == view_) return;
    view_ = view;
    visiblePins_.clear();
    ResetView();
}

void ReporterMap::SetOptions(bool grid, bool borders, bool labels, bool txOnly, bool light, bool detailed)
{
    grid_ = grid;
    borders_ = borders;
    labels_ = labels;
    txOnly_ = txOnly;
    light_ = light;
    SetDetailed(detailed);
    SyncDetailed();
    visiblePins_.clear();
    Refresh(false);
}

void ReporterMap::ResetView()
{
    zoom_ = 1;
    lon_ = lat_ = 0;
    if (view_ == View::Route && !route_.empty())
    {
        double west = route_.front().first, east = west;
        double south = route_.front().second, north = south;
        for (auto [lon, lat] : route_)
        {
            west = std::min(west, lon);
            east = std::max(east, lon);
            south = std::min(south, lat);
            north = std::max(north, lat);
        }
        lon_ = std::remainder((west + east) * 0.5, 360.0);
        lat_ = (south + north) * 0.5;
        zoom_ = std::clamp(std::min(295.0 / std::max(1.0, east - west),
                                  140.0 / std::max(1.0, north - south)), 1.0, 18.0);
        ClampCentre();
    }
    else if (view_ == View::Region && region_)
    {
        lon_ = region_->first;
        lat_ = region_->second;
        zoom_ = selectedGrid_.length() >= 6 ? 48 : 24;
        ClampCentre();
    }
    SyncDetailed(true);
    Refresh(false);
}

void ReporterMap::SetDetailed(bool enabled)
{
    if (detailedRequested_ == enabled)
        return;
    detailedRequested_ = enabled;
    if (!enabled)
    {
        StopDetailed(wxEmptyString);
        return;
    }
#ifdef HORIZON_WEB_MAP
    if (!wxWebView::IsBackendAvailable(wxWebViewBackendEdge))
    {
        StopDetailed(_("Detailed map needs Microsoft Edge WebView2."));
        return;
    }
    auto config = wxWebView::NewConfiguration(wxWebViewBackendEdge);
    config.SetDataPath(wxStandardPaths::Get().GetUserLocalDataDir() + "/ReporterMap");
    detailedView_ = wxWebView::New(config);
    if (!detailedView_)
    {
        StopDetailed(_("Detailed map could not start."));
        return;
    }
    detailedView_->RegisterHandler(wxSharedPtr<wxWebViewHandler>(new MapResources()));
    detailedView_->AddScriptMessageHandler("wxHorizonMap");
    detailedView_->Bind(wxEVT_WEBVIEW_NAVIGATING, [](wxWebViewEvent& event) {
        if (event.GetURL() != MapPage && event.GetURL() != "about:blank")
            event.Veto();
    });
    detailedView_->Bind(wxEVT_WEBVIEW_NEWWINDOW, [](wxWebViewEvent& event) {
        auto url = event.GetURL();
        if (url.StartsWith("https://www.openstreetmap.org/") || url.StartsWith("https://openfreemap.org/"))
            wxLaunchDefaultBrowser(url);
        event.Veto();
    });
    detailedView_->Bind(wxEVT_WEBVIEW_SCRIPT_MESSAGE_RECEIVED, [this](wxWebViewEvent& event) {
        if (event.GetEventObject() != detailedView_)
            return;
        auto message = event.GetString();
        if (message == "ready")
        {
            log_info("Detailed map loaded (%s)", view_ == View::Region ? "region" : view_ == View::Route ? "route" : "stations");
            detailReady_ = true;
            detailLoadTimer_.Stop();
            detailStatus_.clear();
            detailedView_->SetLabel(view_ == View::Region ? "Detailed station region" : "Detailed station map");
            detailedView_->SetSize(GetClientRect());
            detailedView_->Show();
            SyncDetailed(true);
        }
        else if (message == "unavailable")
        {
            StopDetailed(_("Detailed map unavailable. Showing the offline map."));
        }
        else if (message.StartsWith("map-status:"))
        {
            log_info("Detailed map: %s", (const char*)message.Mid(11).Left(180).utf8_str());
        }
        else
        {
            wxString target;
            if (!detailReady_ || !message.StartsWith("select:", &target))
                return;
            unsigned long revision, index;
            if (target.BeforeFirst(':').ToULong(&revision) && target.AfterFirst(':').ToULong(&index) &&
                revision == pinsRevision_ && index < pins_.size() && (!txOnly_ || pins_[index].station.transmitting))
                select_(pins_[index].station);
        }
    });
    detailedView_->Bind(wxEVT_WEBVIEW_ERROR, [this](wxWebViewEvent& event) {
        if (event.GetEventObject() == detailedView_ && event.GetURL() == MapPage)
        {
            log_warn("Could not open the detailed map page: %s", (const char*)event.GetString().utf8_str());
            StopDetailed(_("Detailed map unavailable. Showing the offline map."));
        }
    });
    if (!detailedView_->Create(this, wxID_ANY, MapPage, wxDefaultPosition, GetClientSize()))
    {
        StopDetailed(_("Detailed map could not start."));
        return;
    }
    detailedView_->SetName(view_ == View::Region ? "reporter.detailedRegion" : "reporter.detailedMap");
    detailedView_->SetLabel("Loading detailed map");
    detailedView_->EnableContextMenu(false);
    detailedView_->EnableAccessToDevTools(false);
    detailedView_->Show();
    detailStatus_ = _("Loading detailed map...");
    detailLoadTimer_.StartOnce(23000);
#else
    StopDetailed(_("Detailed map is unavailable in this build."));
#endif
    Refresh(false);
}

void ReporterMap::StopDetailed(const wxString& message)
{
    detailLoadTimer_.Stop();
    detailReady_ = false;
#ifdef HORIZON_WEB_MAP
    if (detailedView_)
    {
        auto view = detailedView_;
        detailedView_ = nullptr;
        view->Hide();
        view->CallAfter([view]() { view->Destroy(); });
    }
#endif
    detailStatus_ = message;
    Refresh(false);
}

void ReporterMap::SyncDetailed(bool recenter)
{
#ifdef HORIZON_WEB_MAP
    if (!detailReady_)
        return;

    std::ostringstream script;
    script.imbue(std::locale::classic());
    script << "horizonUpdate([";
    bool first = true;
    for (size_t i = 0; view_ == View::Stations && i < pins_.size(); ++i)
    {
        const auto& pin = pins_[i];
        if (txOnly_ && !pin.station.transmitting)
            continue;
        if (!first) script << ',';
        first = false;
        script << "{id:" << i << ",revision:" << pinsRevision_ << ",lon:" << pin.lon << ",lat:" << pin.lat
               << ",tx:" << std::boolalpha << pin.station.transmitting
               << ",selected:" << (pin.station.call == selected_) << ",call:";
        WriteCall(script, pin.station.call);
        script << '}';
    }
    script << "]," << std::boolalpha << grid_ << ',' << borders_ << ',' << labels_ << ",[";
    if (view_ == View::Route)
    {
        for (size_t i = 0; i < route_.size(); ++i)
        {
            if (i > 0) script << ',';
            const auto [lon, lat] = route_[i];
            script << '[' << lon << ',' << std::clamp(lat, -85.0, 85.0) << ']';
        }
    }
    script << "],";
    WriteCall(script, home_.empty() ? wxString("Station") : home_);
    script << ',';
    WriteCall(script, selected_);
    script << ',' << recenter << ',';
    if (view_ == View::Region && region_)
    {
        script << '[' << region_->first << ',' << std::clamp(region_->second, -85.0, 85.0)
               << ',' << (selectedGrid_.length() >= 6 ? 8 : 7) << ',';
        WriteCall(script, selectedGrid_.Upper());
        script << ']';
    }
    else
        script << "null";
    script << ',' << int(view_) << ");";
    detailedView_->RunScriptAsync(wxString::FromUTF8(script.str()));
#else
    (void)recenter;
#endif
}

double ReporterMap::ScaleX() const
{
    return std::max(0.01, GetClientSize().x / 360.0 * zoom_);
}

double ReporterMap::ScaleY() const
{
    return std::max(0.01, GetClientSize().y / 180.0 * zoom_);
}

wxPoint ReporterMap::Project(double lon, double lat) const
{
    auto size = GetClientSize();
    return {int(std::lround(size.x * 0.5 + (lon - lon_) * ScaleX())),
            int(std::lround(size.y * 0.5 - (lat - lat_) * ScaleY()))};
}

void ReporterMap::ClampCentre()
{
    auto size = GetClientSize();
    double lonLimit = std::max(0.0, 180 - size.x / (2 * ScaleX()));
    double latLimit = std::max(0.0, 90 - size.y / (2 * ScaleY()));
    lon_ = view_ != View::Stations ? std::remainder(lon_, 360.0) : std::clamp(lon_, -lonLimit, lonLimit);
    lat_ = std::clamp(lat_, -latLimit, latLimit);
}

void ReporterMap::Paint(wxPaintEvent&)
{
    wxAutoBufferedPaintDC dc(this);
    const wxColour ocean = light_ ? wxColour("#D9ECF8") : wxColour("#101F33");
    const wxColour land = light_ ? wxColour("#BED4B7") : wxColour("#244A44");
    const wxColour outline = light_ ? wxColour("#739783") : wxColour("#4E7C72");
    const wxColour text = light_ ? wxColour("#142F49") : wxColour("#F1F6FC");
    dc.SetBackground(wxBrush(ocean));
    dc.Clear();

    const int firstCopy = view_ != View::Stations ? -1 : 0;
    const int lastCopy = view_ != View::Stations ? 1 : 0;
    for (int copy = firstCopy; copy <= lastCopy; ++copy)
    {
        if (copy != 0 && std::abs(lon_ - 360 * copy) >= 180 + 180 / zoom_)
            continue;
        const double shift = 360 * copy;
        for (char layer : {'L', 'W', 'B'})
        {
            if (layer == 'B' && !borders_)
                continue;
            dc.SetPen(wxPen(outline));
            dc.SetBrush(wxBrush(layer == 'W' ? ocean : land));
            for (const auto& shape : WorldShapes())
            {
                if (shape.layer != layer)
                    continue;
                std::vector<wxPoint> points;
                points.reserve(shape.points.size());
                for (auto [lon, lat] : shape.points)
                    points.push_back(Project(lon + shift, lat));
                if (layer == 'B')
                    dc.DrawLines(int(points.size()), points.data());
                else
                    dc.DrawPolygon(int(points.size()), points.data());
            }
        }
        if (grid_)
        {
            dc.SetPen(wxPen(light_ ? wxColour("#95ACB7") : wxColour("#40566B"), 1, wxPENSTYLE_DOT));
            for (int lon = -180; lon <= 180; lon += 30)
                dc.DrawLine(Project(lon + shift, -90), Project(lon + shift, 90));
            for (int lat = -60; lat <= 60; lat += 30)
                dc.DrawLine(Project(-180 + shift, lat), Project(180 + shift, lat));
        }
    }
    if (view_ == View::Route && !route_.empty())
    {
        const double shift = 360 * std::round((lon_ - route_.front().first) / 360);
        for (const auto offset : {shift - 360, shift, shift + 360})
        {
            std::vector<wxPoint> line;
            for (auto [lon, lat] : route_) line.push_back(Project(lon + offset, lat));
            dc.SetPen(wxPen(ocean, FromDIP(5)));
            dc.DrawLines(static_cast<int>(line.size()), line.data());
            dc.SetPen(wxPen(HorizonPalette::Waiting, FromDIP(3)));
            dc.DrawLines(static_cast<int>(line.size()), line.data());
            dc.SetTextBackground(ocean);
            dc.SetBackgroundMode(wxBRUSHSTYLE_SOLID);
            const auto marker = [&](const wxPoint& point, const wxColour& colour, const wxString& name, int y) {
                dc.SetPen(wxPen(ocean, 2));
                dc.SetBrush(wxBrush(colour));
                dc.DrawCircle(point, FromDIP(5));
                dc.SetTextForeground(colour);
                const auto extent = dc.GetTextExtent(name);
                const int x = point.x + extent.x + FromDIP(9) <= GetClientSize().x
                    ? point.x + FromDIP(8) : point.x - extent.x - FromDIP(8);
                dc.DrawText(name, x, point.y + FromDIP(y));
            };
            marker(line.front(), HorizonPalette::Waiting, home_.empty() ? wxString("Station") : home_, -16);
            marker(line.back(), HorizonPalette::Selected, selected_, 4);
        }
    }
    if (view_ == View::Region && region_)
    {
        const double lon = region_->first + 360 * std::round((lon_ - region_->first) / 360);
        const auto point = Project(lon, region_->second);
        dc.SetPen(wxPen(HorizonPalette::Selected, FromDIP(1)));
        dc.SetBrush(*wxTRANSPARENT_BRUSH);
        dc.DrawCircle(point, FromDIP(13));
        dc.SetBrush(wxBrush(HorizonPalette::Selected));
        dc.SetPen(wxPen(ocean, FromDIP(2)));
        dc.DrawCircle(point, FromDIP(6));
        dc.SetTextForeground(text);
        dc.SetTextBackground(ocean);
        dc.SetBackgroundMode(wxBRUSHSTYLE_SOLID);
        const wxString caption = selected_ + "  " + selectedGrid_.Upper();
        const int extent = dc.GetTextExtent(caption).x;
        const int x = point.x + extent + FromDIP(16) <= GetClientSize().x
            ? point.x + FromDIP(15) : point.x - extent - FromDIP(15);
        dc.DrawText(caption, x, point.y - FromDIP(10));
    }
    else if ((view_ == View::Region && !region_) || (view_ == View::Route && route_.empty()))
    {
        const wxString message = view_ == View::Route && !selected_.empty() &&
                GridSquare::IsValid(selectedGrid_)
            ? _("Set your own locator in Reporting to show the route.")
            : _("Select a station with a valid locator.");
        dc.SetTextForeground(text);
        dc.SetTextBackground(ocean);
        dc.SetBackgroundMode(wxBRUSHSTYLE_SOLID);
        const wxSize size = GetClientSize(), extent = dc.GetTextExtent(message);
        dc.DrawText(message, std::max(FromDIP(6), (size.x - extent.x) / 2), (size.y - extent.y) / 2);
    }
    visiblePins_.clear();
    for (int pass = 0; pass < 2; ++pass)
    {
        for (size_t i = 0; view_ == View::Stations && i < pins_.size(); ++i)
        {
            const auto& pin = pins_[i];
            bool selected = pin.station.call == selected_;
            if (selected != (pass == 1) || (txOnly_ && !pin.station.transmitting))
                continue;
            auto pos = Project(pin.lon, pin.lat);
            if (!GetClientRect().Contains(pos))
                continue;
            visiblePins_.emplace_back(pos, i);
            dc.SetPen(wxPen(selected ? HorizonPalette::Selected : ocean, selected ? 2 : 1));
            dc.SetBrush(wxBrush(pin.station.transmitting ? wxColour("#F98A57") : wxColour("#63DCCE")));
            dc.DrawCircle(pos, FromDIP(selected ? 7 : 5));
            if (selected || labels_)
            {
                dc.SetTextForeground(text);
                dc.SetTextBackground(ocean);
                dc.SetBackgroundMode(wxBRUSHSTYLE_SOLID);
                dc.DrawText(pin.station.call, pos + wxPoint(FromDIP(9), -FromDIP(9)));
            }
        }
    }
    if (!detailStatus_.empty())
    {
        dc.SetTextForeground(text);
        dc.SetTextBackground(ocean);
        dc.SetBackgroundMode(wxBRUSHSTYLE_SOLID);
        dc.DrawText(detailStatus_, FromDIP(8), FromDIP(8));
    }
}
