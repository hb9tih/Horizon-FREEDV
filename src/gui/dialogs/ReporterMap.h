#ifndef HORIZON_REPORTER_MAP_H
#define HORIZON_REPORTER_MAP_H
#include <cstdint>
#include <functional>
#include <optional>
#include <vector>
#include <wx/panel.h>
#include <wx/timer.h>

class wxWebView;

struct ReporterMapStation
{
    wxString call;
    wxString grid;
    uint64_t frequency;
    bool transmitting;
    bool operator==(const ReporterMapStation&) const = default;
};

class ReporterMap : public wxPanel
{
public:
    enum class View { Stations, Route, Region };
    ReporterMap(wxWindow* parent, std::function<void(const ReporterMapStation&)> select,
        View view = View::Stations);
    void SetStations(std::vector<ReporterMapStation> stations);
    void SetSelected(const wxString& call, const wxString& grid = {},
        const wxString& home = {}, const wxString& homeGrid = {});
    void SetViewMode(View view);
    void SetOptions(bool grid, bool borders, bool labels, bool txOnly, bool light, bool detailed);
    void ResetView();

private:
    struct Pin
    {
        ReporterMapStation station;
        double lat;
        double lon;
    };
    std::function<void(const ReporterMapStation&)> select_;
    std::vector<ReporterMapStation> stations_;
    std::vector<Pin> pins_;
    std::vector<std::pair<wxPoint, size_t>> visiblePins_;
    wxString selected_, selectedGrid_, home_, homeGrid_;
    View view_;
    std::optional<std::pair<double, double>> region_;
    std::vector<std::pair<double, double>> route_;
    double zoom_ = 1;
    double lon_ = 0;
    double lat_ = 0;
    bool grid_ = true, borders_ = true, labels_ = false, txOnly_ = false, light_ = false;
    bool dragging_ = false;
    wxPoint down_, last_;
    wxWebView* detailedView_ = nullptr;
    bool detailedRequested_ = false;
    bool detailReady_ = false;
    wxString detailStatus_;
    wxTimer detailLoadTimer_{this};
    unsigned long pinsRevision_ = 0;
    void SetDetailed(bool enabled);
    void SyncDetailed(bool recenter = false);
    void StopDetailed(const wxString& message);
    double ScaleX() const;
    double ScaleY() const;
    wxPoint Project(double lon, double lat) const;
    void ClampCentre();
    void Paint(wxPaintEvent&);
};
#endif
