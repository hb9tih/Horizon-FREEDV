#include "../util/HorizonPalette.h"
#include "QrzPanel.h"
#include <algorithm>
#include <stdexcept>
#include <thread>
#include <wx/button.h>
#include <wx/dialog.h>
#include <wx/display.h>
#include <wx/statbmp.h>
#include <wx/intl.h>
#include <wx/msgdlg.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>
#include <wx/utils.h>
#ifdef __WXMSW__
#include <wx/msw/wrapwin.h>
#include <wincred.h>
#include <winhttp.h>
#include <wincodec.h>
#include <xmllite.h>
#include <shlwapi.h>
#include <memory>
#endif
#ifdef HORIZON_QRZ_LINUX
// Pi 500 patch: QRZ on Linux. libsecret (the desktop keyring) stands in for the
// Windows Credential Manager, libcurl for WinHTTP, and wxWidgets' own XML and
// image code for XmlLite and WIC. The Windows code above is unchanged.
#include <cstring>
#include <memory>
#include <mutex>
#include <curl/curl.h>
#include <libsecret/secret.h>
#include <wx/imagjpeg.h>
#include <wx/imagpng.h>
#include <wx/log.h>
#include <wx/mstream.h>
#include <wx/uri.h>
#include <wx/xml/xml.h>
#endif

namespace
{
struct Account
{
    wxString user;
    wxString password;
};
#ifdef __WXMSW__
constexpr const wchar_t* CredentialName = L"Horizon FREEDV/QRZ XML";

Account ReadAccount()
{
    PCREDENTIALW credential = nullptr;
    if (!CredReadW(CredentialName, CRED_TYPE_GENERIC, 0, &credential))
        return {};
    Account account;
    account.user = credential->UserName;
    account.password = wxString::FromUTF8(reinterpret_cast<const char*>(credential->CredentialBlob),
        credential->CredentialBlobSize);
    CredFree(credential);
    return account;
}

bool SaveAccount(const Account& account)
{
    std::string password = account.password.ToStdString(wxConvUTF8);
    if (password.size() > CRED_MAX_CREDENTIAL_BLOB_SIZE)
        return false;
    CREDENTIALW entry{};
    entry.Type = CRED_TYPE_GENERIC;
    entry.TargetName = const_cast<wchar_t*>(CredentialName);
    entry.Persist = CRED_PERSIST_LOCAL_MACHINE;
    std::wstring user = account.user.ToStdWstring();
    entry.UserName = user.data();
    entry.CredentialBlob = reinterpret_cast<LPBYTE>(password.data());
    entry.CredentialBlobSize = static_cast<DWORD>(password.size());
    return CredWriteW(&entry, 0) != FALSE;
}
#elif !defined(HORIZON_QRZ_LINUX)
Account ReadAccount() { return {}; }
#endif

std::string Encode(const wxString& value)
{
    auto input = value.ToStdString(wxConvUTF8);
    std::string result;
    const char* hex = "0123456789ABCDEF";
    for (unsigned char c : input)
    {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
            c == '-' || c == '_' || c == '.' || c == '~')
            result += char(c);
        else
        {
            result += '%';
            result += hex[c >> 4];
            result += hex[c & 15];
        }
    }
    return result;
}

bool ValidCall(const wxString& call)
{
    return !call.empty() && call.size() <= 32 && std::all_of(call.begin(), call.end(), [](wxUniChar c) {
        return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '/' || c == '-';
    });
}

#ifdef __WXMSW__
using HttpHandle = std::unique_ptr<void, decltype(&WinHttpCloseHandle)>;

std::string Request(const wxString& host, const wxString& path, std::string* body, size_t limit)
{
    HttpHandle session(WinHttpOpen(L"Horizon FREEDV/3.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
        WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0), WinHttpCloseHandle);
    if (!session || !WinHttpSetTimeouts(session.get(), 4000, 4000, 4000, 4000))
        throw std::runtime_error("http init");
    HttpHandle connection(WinHttpConnect(session.get(), host.wc_str(), INTERNET_DEFAULT_HTTPS_PORT, 0),
        WinHttpCloseHandle);
    if (!connection)
        throw std::runtime_error("http connect");
    HttpHandle request(WinHttpOpenRequest(connection.get(), body ? L"POST" : L"GET", path.wc_str(), nullptr,
        WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE), WinHttpCloseHandle);
    DWORD disable = WINHTTP_DISABLE_REDIRECTS | WINHTTP_DISABLE_COOKIES;
    DWORD bodySize = body ? static_cast<DWORD>(body->size()) : 0;
    if (!request || !WinHttpSetOption(request.get(), WINHTTP_OPTION_DISABLE_FEATURE, &disable, sizeof(disable)) ||
        !WinHttpSendRequest(request.get(), body ? L"Content-Type: application/x-www-form-urlencoded\r\n" : WINHTTP_NO_ADDITIONAL_HEADERS,
            body ? DWORD(-1) : 0, body ? body->data() : WINHTTP_NO_REQUEST_DATA, bodySize, bodySize, 0) ||
        !WinHttpReceiveResponse(request.get(), nullptr))
        throw std::runtime_error("http request");
    DWORD status = 0;
    DWORD size = sizeof(status);
    if (!WinHttpQueryHeaders(request.get(), WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
        WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX) || status != 200)
        throw std::runtime_error("http status");
    std::string response;
    char chunk[8192];
    DWORD read = 0;
    do
    {
        if (!WinHttpReadData(request.get(), chunk, sizeof(chunk), &read) || response.size() + read > limit)
            throw std::runtime_error("http response");
        response.append(chunk, read);
    } while (read != 0);
    return response;
}

std::string Post(std::string body)
{
    return Request("xmldata.qrz.com", "/xml/current/", &body, 1024 * 1024);
}

template<typename T>
struct ReleaseCom
{
    void operator()(T* object) const { object->Release(); }
};

wxImage DecodePhoto(const std::string& encoded)
{
    struct ComApartment
    {
        HRESULT result = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        ~ComApartment() { if (SUCCEEDED(result)) CoUninitialize(); }
    } apartment;
    if ((FAILED(apartment.result) && apartment.result != RPC_E_CHANGED_MODE) || encoded.empty())
        return {};
    std::unique_ptr<IStream, ReleaseCom<IStream>> stream(
        SHCreateMemStream(reinterpret_cast<const BYTE*>(encoded.data()), static_cast<UINT>(encoded.size())));
    IWICImagingFactory* factoryRaw = nullptr;
    if (!stream || FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr,
            CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factoryRaw))))
        return {};
    std::unique_ptr<IWICImagingFactory, ReleaseCom<IWICImagingFactory>> factory(factoryRaw);
    IWICBitmapDecoder* decoderRaw = nullptr;
    if (FAILED(factory->CreateDecoderFromStream(stream.get(), nullptr, WICDecodeMetadataCacheOnDemand, &decoderRaw)))
        return {};
    std::unique_ptr<IWICBitmapDecoder, ReleaseCom<IWICBitmapDecoder>> decoder(decoderRaw);
    IWICBitmapFrameDecode* frameRaw = nullptr;
    if (FAILED(decoder->GetFrame(0, &frameRaw)))
        return {};
    std::unique_ptr<IWICBitmapFrameDecode, ReleaseCom<IWICBitmapFrameDecode>> frame(frameRaw);
    UINT width = 0, height = 0;
    if (FAILED(frame->GetSize(&width, &height)) || !width || !height ||
        width > 16000 || height > 16000 || uint64_t(width) * height > 64000000)
        return {};

    IWICBitmapSource* source = frame.get();
    std::unique_ptr<IWICBitmapScaler, ReleaseCom<IWICBitmapScaler>> scaler;
    if (std::max(width, height) > 1600)
    {
        const double scale = 1600.0 / std::max(width, height);
        width = std::max(1u, UINT(width * scale));
        height = std::max(1u, UINT(height * scale));
        IWICBitmapScaler* scalerRaw = nullptr;
        if (FAILED(factory->CreateBitmapScaler(&scalerRaw)))
            return {};
        scaler.reset(scalerRaw);
        if (FAILED(scaler->Initialize(frame.get(), width, height, WICBitmapInterpolationModeFant)))
            return {};
        source = scaler.get();
    }

    IWICFormatConverter* formatRaw = nullptr;
    if (FAILED(factory->CreateFormatConverter(&formatRaw)))
        return {};
    std::unique_ptr<IWICFormatConverter, ReleaseCom<IWICFormatConverter>> format(formatRaw);
    if (FAILED(format->Initialize(source, GUID_WICPixelFormat24bppRGB, WICBitmapDitherTypeNone,
        nullptr, 0, WICBitmapPaletteTypeCustom)))
        return {};
    wxImage result(int(width), int(height), false);
    if (!result.IsOk() || FAILED(format->CopyPixels(nullptr, width * 3, width * height * 3, result.GetData())))
        return {};
    return result;
}

std::string FetchPhotoBytes(wxString url)
{
    url.Trim().Trim(false);
    if (url.StartsWith("//"))
        url.Prepend("https:");
    // Only QRZ-hosted images are retrieved, using HTTPS and no credentials.
    URL_COMPONENTS parts{};
    parts.dwStructSize = sizeof(parts);
    parts.dwHostNameLength = parts.dwUrlPathLength = parts.dwExtraInfoLength = DWORD(-1);
    parts.dwUserNameLength = parts.dwPasswordLength = DWORD(-1);
    if (!WinHttpCrackUrl(url.wc_str(), static_cast<DWORD>(url.length()), 0, &parts) ||
        parts.dwUserNameLength || parts.dwPasswordLength ||
        !((parts.nScheme == INTERNET_SCHEME_HTTPS && parts.nPort == INTERNET_DEFAULT_HTTPS_PORT) ||
          (parts.nScheme == INTERNET_SCHEME_HTTP && parts.nPort == INTERNET_DEFAULT_HTTP_PORT)))
        return {};
    wxString host(parts.lpszHostName, parts.dwHostNameLength);
    host.MakeLower();
    if (host != "qrz.com" && !host.EndsWith(".qrz.com"))
        return {};
    if (parts.dwUrlPathLength == 0)
        return {};
    wxString path(parts.lpszUrlPath, parts.dwUrlPathLength);
    if (path.Lower().Contains("nophoto") || path.Lower().Contains("noimage"))
        return {};
    if (parts.dwExtraInfoLength)
        path += wxString(parts.lpszExtraInfo, parts.dwExtraInfoLength).BeforeFirst('#');
    try { return Request(host, path, nullptr, 6 * 1024 * 1024); }
    catch (const std::runtime_error&) { return {}; }
}

std::map<wxString, wxString> Parse(const std::string& xml)
{
    std::unique_ptr<IStream, ReleaseCom<IStream>> stream(
        SHCreateMemStream(reinterpret_cast<const BYTE*>(xml.data()), static_cast<UINT>(xml.size())));
    IXmlReader* raw = nullptr;
    if (!stream || FAILED(CreateXmlReader(__uuidof(IXmlReader), reinterpret_cast<void**>(&raw), nullptr)))
        throw std::runtime_error("xml init");
    std::unique_ptr<IXmlReader, ReleaseCom<IXmlReader>> reader(raw);
    if (FAILED(reader->SetProperty(XmlReaderProperty_DtdProcessing, DtdProcessing_Prohibit)) ||
        FAILED(reader->SetInput(stream.get())))
        throw std::runtime_error("xml input");

    std::map<wxString, wxString> fields;
    wxString group, field;
    XmlNodeType type;
    bool root = false;
    HRESULT status;
    while ((status = reader->Read(&type)) == S_OK)
    {
        UINT depth = 0;
        reader->GetDepth(&depth);
        if (type == XmlNodeType_Element && depth <= 2)
        {
            const wchar_t* name = nullptr;
            reader->GetLocalName(&name, nullptr);
            wxString tag(name);
            if (depth == 0) root = tag == "QRZDatabase";
            if (depth == 1) group = tag;
            if (depth == 2) field = tag;
        }
        if ((type == XmlNodeType_Text || type == XmlNodeType_CDATA) && depth == 3 &&
            (group == "Session" || group == "Callsign"))
        {
            const wchar_t* value = nullptr;
            UINT length = 0;
            if (SUCCEEDED(reader->GetValue(&value, &length)))
                fields[group + "/" + field] += wxString(value, length);
        }
    }
    if (FAILED(status) || !root)
        throw std::runtime_error("xml response");
    return fields;
}
#endif
#ifdef HORIZON_QRZ_LINUX
// ---- Pi 500 patch: Linux QRZ support -------------------------------------

// The login lives in the desktop keyring (gnome-keyring's Secret Service),
// never in a file: one item, found by "app", carrying the username as an
// attribute and the password as the secret.
constexpr const char* KeyringApp = "horizon-freedv-qrz";

const SecretSchema* KeyringSchema()
{
    static const SecretSchema schema = {
        "org.horizonfreedv.QRZ", SECRET_SCHEMA_NONE,
        {
            {"app", SECRET_SCHEMA_ATTRIBUTE_STRING},
            {"user", SECRET_SCHEMA_ATTRIBUTE_STRING},
            {nullptr, SECRET_SCHEMA_ATTRIBUTE_STRING},
        },
        0, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr
    };
    return &schema;
}

Account ReadAccount()
{
    GError* error = nullptr;
    GList* items = secret_password_search_sync(KeyringSchema(),
        static_cast<SecretSearchFlags>(SECRET_SEARCH_LOAD_SECRETS | SECRET_SEARCH_UNLOCK),
        nullptr, &error, "app", KeyringApp, nullptr);
    if (error)
    {
        g_error_free(error);
        return {};
    }
    Account account;
    if (items)
    {
        auto* item = static_cast<SecretRetrievable*>(items->data);
        if (GHashTable* attributes = secret_retrievable_get_attributes(item))
        {
            if (auto* user = static_cast<const char*>(g_hash_table_lookup(attributes, "user")))
                account.user = wxString::FromUTF8(user);
            g_hash_table_unref(attributes);
        }
        GError* secretError = nullptr;
        if (SecretValue* value = secret_retrievable_retrieve_secret_sync(item, nullptr, &secretError))
        {
            if (const char* text = secret_value_get_text(value))
                account.password = wxString::FromUTF8(text);
            secret_value_unref(value);
        }
        if (secretError)
            g_error_free(secretError);
    }
    g_list_free_full(items, g_object_unref);
    return account;
}

bool ClearAccount()
{
    GError* error = nullptr;
    secret_password_clear_sync(KeyringSchema(), nullptr, &error, "app", KeyringApp, nullptr);
    if (error)
    {
        g_error_free(error);
        return false;
    }
    return true; // also true when there was nothing to remove
}

bool SaveAccount(const Account& account)
{
    // One login only: clear any earlier one first, so a changed username
    // cannot leave the old item behind to be found instead.
    if (!ClearAccount())
        return false;
    const std::string user = account.user.ToStdString(wxConvUTF8);
    const std::string password = account.password.ToStdString(wxConvUTF8);
    GError* error = nullptr;
    const gboolean stored = secret_password_store_sync(KeyringSchema(), SECRET_COLLECTION_DEFAULT,
        "Horizon FREEDV: QRZ XML login", password.c_str(), nullptr, &error,
        "app", KeyringApp, "user", user.c_str(), nullptr);
    if (error)
    {
        g_error_free(error);
        return false;
    }
    return stored;
}

struct Sink
{
    std::string* data;
    size_t limit;
};

size_t CurlWrite(char* chunk, size_t size, size_t count, void* target)
{
    auto* sink = static_cast<Sink*>(target);
    const size_t bytes = size * count;
    if (sink->data->size() + bytes > sink->limit)
        return 0; // over the limit: curl aborts the transfer
    sink->data->append(chunk, bytes);
    return bytes;
}

// As the WinHTTP version: HTTPS only, no redirects, no cookies, 200 or nothing.
std::string Request(const wxString& host, const wxString& path, std::string* body, size_t limit)
{
    static std::once_flag initialised;
    std::call_once(initialised, [] { curl_global_init(CURL_GLOBAL_DEFAULT); });
    std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> curl(curl_easy_init(), curl_easy_cleanup);
    if (!curl)
        throw std::runtime_error("http init");
    const std::string url = "https://" + host.ToStdString(wxConvUTF8) + path.ToStdString(wxConvUTF8);
    std::string response;
    Sink sink{&response, limit};
    curl_easy_setopt(curl.get(), CURLOPT_URL, url.c_str());
#if LIBCURL_VERSION_NUM >= 0x075500
    curl_easy_setopt(curl.get(), CURLOPT_PROTOCOLS_STR, "https");
#else
    curl_easy_setopt(curl.get(), CURLOPT_PROTOCOLS, long(CURLPROTO_HTTPS));
#endif
    curl_easy_setopt(curl.get(), CURLOPT_FOLLOWLOCATION, 0L);
    // IPv4 only, with 10 s to connect (8 Dec 2026): on the Pi 500's 4G router a
    // paired IPv4+IPv6 lookup stalled 8 times in 15, each for the resolver's
    // 5 s retry, which the 4 s limit copied from WinHTTP turned into "QRZ is
    // unavailable". IPv4-only lookups stalled 0 times in 15; the Pi has no IPv6.
    curl_easy_setopt(curl.get(), CURLOPT_IPRESOLVE, long(CURL_IPRESOLVE_V4));
    curl_easy_setopt(curl.get(), CURLOPT_CONNECTTIMEOUT_MS, 10000L);
    curl_easy_setopt(curl.get(), CURLOPT_TIMEOUT_MS, 20000L);
    curl_easy_setopt(curl.get(), CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl.get(), CURLOPT_USERAGENT, "Horizon FREEDV/3.0");
    curl_easy_setopt(curl.get(), CURLOPT_WRITEFUNCTION, CurlWrite);
    curl_easy_setopt(curl.get(), CURLOPT_WRITEDATA, &sink);
    if (body)
    {
        curl_easy_setopt(curl.get(), CURLOPT_POSTFIELDS, body->c_str());
        curl_easy_setopt(curl.get(), CURLOPT_POSTFIELDSIZE, long(body->size()));
    }
    char reason[CURL_ERROR_SIZE] = {};
    curl_easy_setopt(curl.get(), CURLOPT_ERRORBUFFER, reason);
    const CURLcode code = curl_easy_perform(curl.get());
    if (code != CURLE_OK)
        throw std::runtime_error(std::string("http request: ") + curl_easy_strerror(code) +
            (reason[0] ? std::string(" (") + reason + ")" : std::string()));
    long status = 0;
    curl_easy_getinfo(curl.get(), CURLINFO_RESPONSE_CODE, &status);
    if (status != 200)
        throw std::runtime_error("http status");
    return response;
}

std::string Post(std::string body)
{
    return Request("xmldata.qrz.com", "/xml/current/", &body, 1024 * 1024);
}

// Reads a PNG's or JPEG's size from its header, so an oversized photo is
// refused BEFORE it is decoded (the Pi 500 has little memory to spare).
bool PhotoDimensions(const std::string& bytes, uint32_t& width, uint32_t& height)
{
    auto at = [&](size_t i) { return uint32_t(static_cast<unsigned char>(bytes[i])); };
    static const char png[] = "\x89PNG\r\n\x1a\n";
    if (bytes.size() >= 24 && std::memcmp(bytes.data(), png, 8) == 0)
    {
        width = at(16) << 24 | at(17) << 16 | at(18) << 8 | at(19);
        height = at(20) << 24 | at(21) << 16 | at(22) << 8 | at(23);
        return true;
    }
    if (bytes.size() >= 4 && at(0) == 0xFF && at(1) == 0xD8)
    {
        size_t i = 2;
        while (i + 9 < bytes.size())
        {
            if (at(i) != 0xFF) return false;
            const uint32_t marker = at(i + 1);
            if (marker == 0xFF) { ++i; continue; }
            if (marker == 0x01 || (marker >= 0xD0 && marker <= 0xD8)) { i += 2; continue; }
            const uint32_t length = at(i + 2) << 8 | at(i + 3);
            if (marker >= 0xC0 && marker <= 0xCF && marker != 0xC4 && marker != 0xC8 && marker != 0xCC)
            {
                height = at(i + 5) << 8 | at(i + 6);
                width = at(i + 7) << 8 | at(i + 8);
                return true;
            }
            if (length < 2) return false;
            i += 2 + length;
        }
    }
    return false; // not a PNG or JPEG we can size: refuse it
}

wxImage DecodePhoto(const std::string& encoded)
{
    uint32_t width = 0, height = 0;
    if (encoded.empty() || !PhotoDimensions(encoded, width, height) || !width || !height ||
        width > 16000 || height > 16000 || uint64_t(width) * height > 64000000)
        return {};
    wxMemoryInputStream input(encoded.data(), encoded.size());
    wxImage image;
    {
        wxLogNull quiet;
        if (!image.LoadFile(input, wxBITMAP_TYPE_ANY) || !image.IsOk())
            return {};
    }
    const int longest = std::max(image.GetWidth(), image.GetHeight());
    if (longest > 1600)
    {
        const double scale = 1600.0 / longest;
        image.Rescale(std::max(1, int(image.GetWidth() * scale)),
            std::max(1, int(image.GetHeight() * scale)), wxIMAGE_QUALITY_HIGH);
    }
    return image;
}

std::string FetchPhotoBytes(wxString url)
{
    url.Trim().Trim(false);
    if (url.StartsWith("//"))
        url.Prepend("https:");
    // Only QRZ-hosted images are retrieved, using HTTPS and no credentials.
    wxURI uri(url);
    const wxString scheme = uri.GetScheme().Lower();
    if ((scheme != "https" && scheme != "http") || uri.HasUserInfo())
        return {};
    if (uri.HasPort() && !((scheme == "https" && uri.GetPort() == "443") ||
                           (scheme == "http" && uri.GetPort() == "80")))
        return {};
    wxString host = uri.GetServer().Lower();
    if (host != "qrz.com" && !host.EndsWith(".qrz.com"))
        return {};
    wxString path = uri.GetPath();
    if (path.empty() || path.Lower().Contains("nophoto") || path.Lower().Contains("noimage"))
        return {};
    if (uri.HasQuery())
        path += "?" + uri.GetQuery();
    try { return Request(host, path, nullptr, 6 * 1024 * 1024); }
    catch (const std::runtime_error&) { return {}; }
}

std::map<wxString, wxString> Parse(const std::string& xml)
{
    // As XmlLite with DTD processing prohibited: refuse DTDs outright.
    if (xml.find("<!DOCTYPE") != std::string::npos || xml.find("<!ENTITY") != std::string::npos)
        throw std::runtime_error("xml dtd");
    wxMemoryInputStream input(xml.data(), xml.size());
    wxXmlDocument document;
    {
        wxLogNull quiet; // a parse error must not pop up a dialog from this thread
        if (!document.Load(input))
            throw std::runtime_error("xml response");
    }
    const wxXmlNode* root = document.GetRoot();
    if (!root || root->GetName() != "QRZDatabase")
        throw std::runtime_error("xml response");
    std::map<wxString, wxString> fields;
    for (auto* group = root->GetChildren(); group; group = group->GetNext())
    {
        if (group->GetType() != wxXML_ELEMENT_NODE)
            continue;
        const wxString groupName = group->GetName();
        if (groupName != "Session" && groupName != "Callsign")
            continue;
        for (auto* field = group->GetChildren(); field; field = field->GetNext())
            if (field->GetType() == wxXML_ELEMENT_NODE)
                fields[groupName + "/" + field->GetName()] += field->GetNodeContent();
    }
    return fields;
}
#endif // HORIZON_QRZ_LINUX
}

QrzPanel::QrzPanel(wxWindow* parent) : wxPanel(parent)
{
    SetName("main.qrzPanel");
#ifdef HORIZON_QRZ_LINUX
    // Pi 500 patch: QRZ photos are JPEG or PNG; register the decoders here, on
    // the main thread, as nothing else in Horizon does on Linux.
    if (!wxImage::FindHandler(wxBITMAP_TYPE_JPEG))
        wxImage::AddHandler(new wxJPEGHandler);
    if (!wxImage::FindHandler(wxBITMAP_TYPE_PNG))
        wxImage::AddHandler(new wxPNGHandler);
#endif
    SetBackgroundColour(HorizonPalette::Card);
    SetForegroundColour(HorizonPalette::Text);
    auto frame = new wxBoxSizer(wxHORIZONTAL);
    accent_ = new wxPanel(this);
    accent_->SetBackgroundColour(HorizonPalette::Border);
    accent_->SetMinSize(FromDIP(wxSize(3, 1)));
    frame->Add(accent_, 0, wxEXPAND);
    auto outer = new wxBoxSizer(wxVERTICAL);
    auto heading = new wxBoxSizer(wxHORIZONTAL);
    auto title = new wxStaticText(this, wxID_ANY, _("QRZ Station"));
    title->SetForegroundColour(HorizonPalette::Selected);
    title->SetFont(title->GetFont().Bold());
    heading->Add(title, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
    auto account = new wxButton(this, wxID_ANY, _("QRZ account..."));
    account->SetName("main.qrzAccount");
    web_ = new wxButton(this, wxID_ANY, _("Open QRZ"));
    web_->Enable(false);
    heading->Add(account, 0, wxRIGHT, FromDIP(7));
    heading->Add(web_, 0);
    outer->Add(heading, 0, wxEXPAND | wxBOTTOM, FromDIP(7));

    auto content = new wxBoxSizer(wxHORIZONTAL);
    auto labels = new wxBoxSizer(wxVERTICAL);
    callLabel_ = new wxStaticText(this, wxID_ANY, _("Select a station"),
        wxDefaultPosition, wxDefaultSize, wxST_NO_AUTORESIZE | wxST_ELLIPSIZE_END);
    callLabel_->SetName("main.qrzCallsign");
    auto callFont = callLabel_->GetFont().Bold();
    callFont.SetPointSize(callFont.GetPointSize() + 10);
    callLabel_->SetFont(callFont);
    callLabel_->SetMinSize(wxSize(FromDIP(160), callLabel_->GetCharHeight()));
    callLabel_->SetForegroundColour(HorizonPalette::Text);
    labels->Add(callLabel_, 0, wxEXPAND | wxBOTTOM, FromDIP(4));

    stationLabel_ = new wxStaticText(this, wxID_ANY, _("FreeDV Reporter"),
        wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
    stationLabel_->SetName("main.qrzStation");
    stationLabel_->SetForegroundColour(HorizonPalette::Muted);
    labels->Add(stationLabel_, 0, wxEXPAND | wxBOTTOM, FromDIP(8));
    auto divider = new wxPanel(this);
    divider->SetBackgroundColour(HorizonPalette::Border);
    divider->SetMinSize(FromDIP(wxSize(1, 1)));
    labels->Add(divider, 0, wxEXPAND | wxBOTTOM, FromDIP(8));
    operatorLabel_ = new wxStaticText(this, wxID_ANY, wxEmptyString,
        wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
    operatorLabel_->SetName("main.qrzOperator");
    operatorLabel_->SetForegroundColour(HorizonPalette::Text);
    operatorLabel_->SetFont(operatorLabel_->GetFont().Bold().Larger());
    operatorLabel_->Hide();
    labels->Add(operatorLabel_, 0, wxEXPAND | wxBOTTOM, FromDIP(4));
    details_ = new wxStaticText(this, wxID_ANY, wxEmptyString);
    details_->SetName("main.qrzDetails");
    details_->SetForegroundColour(HorizonPalette::Text);
    details_->SetFont(details_->GetFont().Larger());
    labels->Add(details_, 0, wxEXPAND);
    content->Add(labels, 1, wxEXPAND | wxRIGHT, FromDIP(16));

    photoWell_ = new wxPanel(this);
    photoWell_->SetBackgroundColour(HorizonPalette::Well);
    photoWell_->SetMinSize(FromDIP(wxSize(138, 112)));
    auto photoSizer = new wxBoxSizer(wxVERTICAL);
    photoButton_ = new wxButton(photoWell_, wxID_ANY, wxEmptyString,
        wxDefaultPosition, FromDIP(wxSize(138, 112)), wxBORDER_NONE);
    photoButton_->SetName("main.qrzPhoto");
    photoButton_->SetToolTip(_("Click to enlarge the QRZ profile photo."));
    photoButton_->Enable(false);
    photoButton_->Hide();
    photoPlaceholder_ = new wxStaticText(photoWell_, wxID_ANY, _("QRZ"),
        wxDefaultPosition, FromDIP(wxSize(130, -1)), wxALIGN_CENTER | wxST_ELLIPSIZE_END);
    photoPlaceholder_->SetName("main.qrzPhotoPlaceholder");
    photoPlaceholder_->SetForegroundColour(HorizonPalette::Selected);
    auto placeholderFont = photoPlaceholder_->GetFont().Bold();
    placeholderFont.SetPointSize(placeholderFont.GetPointSize() + 5);
    photoPlaceholder_->SetFont(placeholderFont);
    photoPlaceholder_->SetToolTip(_("No QRZ photo is available for this station."));
    photoSizer->Add(photoButton_, 1, wxEXPAND);
    photoSizer->AddStretchSpacer();
    photoSizer->Add(photoPlaceholder_, 0, wxALIGN_CENTER_HORIZONTAL);
    photoSizer->AddStretchSpacer();
    photoWell_->SetSizer(photoSizer);
    content->Add(photoWell_, 0, wxALIGN_CENTER_VERTICAL);
    outer->Add(content, 1, wxEXPAND);
    frame->Add(outer, 1, wxEXPAND | wxALL, FromDIP(10));
    frame->SetMinSize(FromDIP(wxSize(-1, 166)));
    photoButton_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { EnlargePhoto(); });
    SetSizer(frame);
    Bind(wxEVT_TIMER, &QrzPanel::Poll, this, timer_.GetId());
    account->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { ShowAccountSettings(); });
    web_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        if (ValidCall(call_))
            wxLaunchDefaultBrowser("https://www.qrz.com/db/" + wxString::FromUTF8(Encode(call_)));
    });
}

void QrzPanel::ShowAccountSettings()
{
#if defined(__WXMSW__) || defined(HORIZON_QRZ_LINUX)
    auto account = ReadAccount();
    wxDialog dialog(this, wxID_ANY, _("QRZ account"));
    auto outer = new wxBoxSizer(wxVERTICAL);
    outer->Add(new wxStaticText(&dialog, wxID_ANY, _("Use your QRZ account with XML Logbook Data access.")),
        0, wxALL, FromDIP(10));
    auto fields = new wxFlexGridSizer(2, FromDIP(6), FromDIP(10));
    fields->AddGrowableCol(1);
    auto user = new wxTextCtrl(&dialog, wxID_ANY, account.user);
    user->SetName("qrz.username");
    auto password = new wxTextCtrl(&dialog, wxID_ANY, account.password, wxDefaultPosition, wxDefaultSize, wxTE_PASSWORD);
    password->SetName("qrz.password");
    fields->Add(new wxStaticText(&dialog, wxID_ANY, _("Username")), 0, wxALIGN_CENTER_VERTICAL);
    fields->Add(user, 1, wxEXPAND);
    fields->Add(new wxStaticText(&dialog, wxID_ANY, _("Password")), 0, wxALIGN_CENTER_VERTICAL);
    fields->Add(password, 1, wxEXPAND);
    outer->Add(fields, 0, wxEXPAND | wxLEFT | wxRIGHT, FromDIP(10));
    auto buttons = new wxBoxSizer(wxHORIZONTAL);
    auto remove = new wxButton(&dialog, wxID_ANY, _("Remove credentials"));
    remove->Enable(!account.user.empty());
    buttons->Add(remove, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
    buttons->Add(dialog.CreateStdDialogButtonSizer(wxOK | wxCANCEL), 1, wxEXPAND);
    outer->Add(buttons, 0, wxEXPAND | wxALL, FromDIP(10));
    dialog.SetSizerAndFit(outer);
    dialog.CentreOnParent();
    remove->Bind(wxEVT_BUTTON, [&](wxCommandEvent&) {
#ifdef __WXMSW__
        if (!CredDeleteW(CredentialName, CRED_TYPE_GENERIC, 0) && GetLastError() != ERROR_NOT_FOUND)
        {
            wxMessageBox(_("Windows could not remove the QRZ credentials."), _("QRZ account"), wxOK | wxICON_ERROR, &dialog);
            return;
        }
#else
        if (!ClearAccount())
        {
            wxMessageBox(_("The keyring could not remove the QRZ credentials."), _("QRZ account"), wxOK | wxICON_ERROR, &dialog);
            return;
        }
#endif
        dialog.EndModal(wxID_APPLY);
    });
    dialog.Bind(wxEVT_BUTTON, [&](wxCommandEvent&) {
        auto name = user->GetValue().Trim().Trim(false);
        if (name.empty() || password->GetValue().empty())
        {
            wxMessageBox(_("Enter a username and password."), _("QRZ account"), wxOK | wxICON_INFORMATION, &dialog);
            return;
        }
        if (!SaveAccount({name, password->GetValue()}))
        {
#ifdef __WXMSW__
            wxMessageBox(_("Windows could not save the QRZ credentials."), _("QRZ account"), wxOK | wxICON_ERROR, &dialog);
#else
            wxMessageBox(_("The keyring could not save the QRZ credentials. Is it unlocked?"), _("QRZ account"), wxOK | wxICON_ERROR, &dialog);
#endif
            return;
        }
        dialog.EndModal(wxID_OK);
    }, wxID_OK);
    if (dialog.ShowModal() != wxID_CANCEL)
    {
        session_.clear();
        ++revision_;
        if (ValidCall(call_)) Lookup();
    }
#else
    wxMessageBox(_("Integrated QRZ sign-in is available in the Windows version."), _("QRZ account"), wxOK, this);
#endif
}

void QrzPanel::SetSelectionVisible(bool selected)
{
    accent_->SetBackgroundColour(selected ? HorizonPalette::Selected : HorizonPalette::Border);
    callLabel_->SetForegroundColour(selected ? HorizonPalette::Selected : HorizonPalette::Text);
    accent_->Refresh();
    callLabel_->Refresh();
}

void QrzPanel::SelectStation(const wxString& call, const wxString& grid, uint64_t frequency)
{
    auto normalized = call.Upper();
    if (!ValidCall(normalized))
        return;
    callLabel_->SetLabelText(normalized);
    SetSelectionVisible(true);
    wxString station = _("FreeDV Reporter");
    if (!grid.empty()) station += "   |   " + grid;
    if (frequency > 0) station += wxString::Format("   |   %.4f MHz", frequency / 1e6);
    stationLabel_->SetLabelText(station);
    web_->Enable();
    if (call_ == normalized)
    {
        Layout();
        return;
    }
    call_ = normalized;
    ++revision_;
    Lookup();
}

void QrzPanel::Lookup()
{
    SetPhoto(wxImage());
    operatorLabel_->Hide();
    auto account = ReadAccount();
    if (account.user.empty() || account.password.empty())
    {
        details_->SetLabelText(_("Add your QRZ credentials in Settings to load the station profile."));
        Layout();
        return;
    }
    details_->SetLabelText(_("Loading QRZ profile..."));
    Layout();
    if (pending_.valid())
        return;
    auto call = call_;
    auto session = session_;
    std::promise<Result> promise;
    pending_ = promise.get_future();
    runningRevision_ = revision_;
    try
    {
        std::thread([account = std::move(account), call, session, promise = std::move(promise)]() mutable {
            try { promise.set_value(Fetch(account.user, account.password, session, call)); }
            catch (...) { promise.set_exception(std::current_exception()); }
        }).detach();
        timer_.Start(150);
    }
    catch (...)
    {
        pending_ = {};
        details_->SetLabelText(_("Unable to start the QRZ lookup."));
        Layout();
    }
}

void QrzPanel::Poll(wxTimerEvent&)
{
    if (pending_.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
        return;
    timer_.Stop();
    Result result;
    try { result = pending_.get(); }
    catch (...) { result.error = _("QRZ is unavailable. Check the connection and try again."); }
    if (runningRevision_ != revision_)
    {
        Lookup();
        return;
    }
    session_ = result.session;
    ShowResult(result);
}

QrzPanel::Result QrzPanel::Fetch(const wxString& user, const wxString& password,
    const wxString& currentSession, const wxString& call)
{
#if defined(__WXMSW__) || defined(HORIZON_QRZ_LINUX)
    Result result;
    result.session = currentSession;
    for (int attempt = 0; attempt < 2; ++attempt)
    {
        if (result.session.empty())
        {
            auto login = Parse(Post("username=" + Encode(user) + "&password=" + Encode(password) +
                "&agent=Horizon%20FREEDV%2F3.0"));
            result.session = login["Session/Key"];
            if (result.session.empty())
            {
                result.error = _("QRZ sign-in failed. Check your username, password and XML access.");
                return result;
            }
        }
        result.fields = Parse(Post("s=" + Encode(result.session) + "&callsign=" + Encode(call)));
        if (!result.fields["Callsign/call"].empty())
        {
            auto url = result.fields["Callsign/image"];
            if (!url.empty())
                result.photo = DecodePhotoBytes(FetchPhotoBytes(url));
            return result;
        }
        auto error = result.fields["Session/Error"].Lower();
        if (attempt == 0 && !error.Contains("not found") && result.fields["Session/Key"].empty())
        {
            result.session.clear();
            continue;
        }
        result.error = error.Contains("not found")
            ? _("Callsign not found on QRZ.")
            : _("QRZ returned no profile. Check your XML Logbook Data access.");
        return result;
    }
    return result;
#else
    (void)user; (void)password; (void)currentSession; (void)call;
    return {};
#endif
}

wxImage QrzPanel::DecodePhotoBytes(const std::string& bytes)
{
#if defined(__WXMSW__) || defined(HORIZON_QRZ_LINUX)
    return DecodePhoto(bytes);
#else
    (void)bytes;
    return {};
#endif
}

void QrzPanel::ShowResult(const Result& result)
{
    SetPhoto(result.photo);
    if (!result.error.empty())
        details_->SetLabelText(result.error);
    else
    {
        auto field = [&](const char* key) {
            auto entry = result.fields.find("Callsign/" + wxString::FromAscii(key));
            if (entry == result.fields.end()) return wxString();
            wxString value = entry->second.Left(85);
            value.Replace("\r", " ");
            value.Replace("\n", " ");
            return value.Trim().Trim(false);
        };
        auto name = (field("fname") + " " + field("name")).Trim().Trim(false);
        operatorLabel_->SetLabelText(name);
        operatorLabel_->Show(!name.empty());
        auto place = field("addr2");
        auto country = field("country");
        if (!country.empty()) place += (place.empty() ? "" : ", ") + country;
        auto grid = field("grid");
        wxString text;
        for (const auto& line : {place, grid.empty() ? wxString() : _("QRZ locator") + "   " + grid})
        {
            if (!line.empty())
                text += (text.empty() ? "" : "\n") + line;
        }
        details_->SetLabelText(text.empty() ? _("Profile available on QRZ.") : text);
    }
    Layout();
}

namespace
{
wxBitmap PhotoBitmap(const wxImage& image, wxSize bounds)
{
    auto scale = std::min(bounds.x / double(image.GetWidth()), bounds.y / double(image.GetHeight()));
    return wxBitmap(image.Scale(std::max(1, int(image.GetWidth() * scale)),
        std::max(1, int(image.GetHeight() * scale)), wxIMAGE_QUALITY_HIGH));
}
}

void QrzPanel::SetPhoto(const wxImage& image)
{
    photo_ = image;
    const bool hasPhoto = photo_.IsOk();
    photoButton_->SetBitmap(hasPhoto ? PhotoBitmap(photo_, FromDIP(wxSize(130, 104))) : wxNullBitmap);
    photoButton_->Enable(hasPhoto);
    photoPlaceholder_->SetLabelText(call_.empty() ? _("QRZ") : call_);
    auto layout = photoWell_->GetSizer();
    layout->Show(size_t(1), !hasPhoto);
    layout->Show(size_t(3), !hasPhoto);
    photoButton_->Show(hasPhoto);
    photoPlaceholder_->Show(!hasPhoto);
    photoWell_->Layout();
}

void QrzPanel::EnlargePhoto()
{
    if (!photo_.IsOk())
        return;
    wxDialog dialog(this, wxID_ANY, _("QRZ photo") + " - " + call_);
    dialog.SetName("qrz.enlargedPhoto");
    auto* sizer = new wxBoxSizer(wxVERTICAL);
    auto display = wxDisplay::GetFromWindow(this);
    auto area = wxDisplay(display == wxNOT_FOUND ? 0 : unsigned(display)).GetClientArea().GetSize();
    auto bitmap = PhotoBitmap(photo_, wxSize(area.x * 4 / 5, area.y * 3 / 4));
    sizer->Add(new wxStaticBitmap(&dialog, wxID_ANY, bitmap), 0, wxALIGN_CENTER | wxALL, FromDIP(12));
    sizer->Add(dialog.CreateStdDialogButtonSizer(wxOK), 0, wxALIGN_CENTER | wxBOTTOM, FromDIP(12));
    dialog.SetSizerAndFit(sizer);
    dialog.CentreOnParent();
    dialog.ShowModal();
}
