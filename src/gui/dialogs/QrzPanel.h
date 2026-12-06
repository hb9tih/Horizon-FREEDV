#ifndef HORIZON_QRZ_PANEL_H
#define HORIZON_QRZ_PANEL_H
#include <cstdint>
#include <future>
#include <map>
#include <string>
#include <wx/image.h>
#include <wx/panel.h>
#include <wx/timer.h>

class wxButton;
class wxStaticText;

class QrzPanel : public wxPanel
{
public:
    explicit QrzPanel(wxWindow* parent);
    void ShowAccountSettings();
    void SetSelectionVisible(bool selected);
    void SelectStation(const wxString& call, const wxString& grid, uint64_t frequency);

private:
    friend class TestAgent;
    static wxImage DecodePhotoBytes(const std::string& bytes);
    struct Result
    {
        wxString session;
        wxString error;
        wxImage photo;
        std::map<wxString, wxString> fields;
    };
    wxPanel* accent_;
    wxStaticText* callLabel_;
    wxStaticText* stationLabel_;
    wxStaticText* operatorLabel_;
    wxStaticText* details_;
    wxButton* web_;
    wxButton* photoButton_;
    wxStaticText* photoPlaceholder_;
    wxPanel* photoWell_;
    wxImage photo_;
    void SetPhoto(const wxImage& image);
    void EnlargePhoto();
    wxTimer timer_{this};
    wxString call_, session_;
    unsigned revision_ = 0, runningRevision_ = 0;
    std::future<Result> pending_;
    void Lookup();
    void Poll(wxTimerEvent&);
    void ShowResult(const Result&);
    static Result Fetch(const wxString& user, const wxString& password, const wxString& session, const wxString& call);
};
#endif
