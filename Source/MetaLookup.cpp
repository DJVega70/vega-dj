#include "MetaLookup.h"
#include <mutex>
#include <set>

namespace metalookup
{
namespace
{
    const char* userAgent() { return "VegaProductionsDJ/1.0 ( https://github.com/DJVega70/vega-dj )"; }

    /** MusicBrainz: about one request a second per application. */
    void waitTurn()
    {
        static std::mutex m;
        static double last = 0;
        const std::lock_guard<std::mutex> l (m);
        const double now = juce::Time::getMillisecondCounterHiRes();
        if (last > 0 && now - last < 1100.0) juce::Thread::sleep ((int) (1100.0 - (now - last)));
        last = juce::Time::getMillisecondCounterHiRes();
    }

    /** GET a URL. Windows: the system's curl.exe (it sends our User-Agent; WinINet would say "juce"), else JUCE's own HTTP. */
    bool httpGet (const juce::String& url, const juce::String& accept, int& status, juce::MemoryBlock& body)
    {
        status = 0;
        body.reset();
       #if JUCE_WINDOWS
        const auto curl = juce::File::getSpecialLocation (juce::File::windowsSystemDirectory).getChildFile ("curl.exe");
        if (curl.existsAsFile())
        {
            const auto tmp = juce::File::createTempFile (".vegahttp");
            juce::ChildProcess p;
            if (p.start (juce::StringArray { curl.getFullPathName(), "-s", "-L", "--max-redirs", "6", "--connect-timeout", "15", "--max-time", "40",
                                             "-A", userAgent(), "-H", "Accept: " + accept, "-o", tmp.getFullPathName(), "-w", "%{http_code}", url },
                         juce::ChildProcess::wantStdOut))
            {
                const auto out = p.readAllProcessOutput().trim();
                p.waitForProcessToFinish (45000);
                status = out.getTrailingIntValue();
                tmp.loadFileAsData (body);
                tmp.deleteFile();
                return status > 0;
            }
            tmp.deleteFile();
        }
       #endif
        auto o = juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inAddress)
                     .withExtraHeaders (juce::String ("User-Agent: ") + userAgent() + "\r\nAccept: " + accept)
                     .withConnectionTimeoutMs (15000)
                     .withNumRedirectsToFollow (6)
                     .withStatusCode (&status);
        auto in = juce::URL (url).createInputStream (o);
        if (in == nullptr) return false;
        in->readIntoMemoryBlock (body, 20 << 20);
        return true;
    }

    juce::String words (const juce::String& s)   // safe inside a Lucene query
    {
        juce::String out;
        for (auto c : s) out << (juce::CharacterFunctions::isLetterOrDigit (c) || c == '\'' ? juce::String::charToString (c) : juce::String (" "));
        return out.replace ("'", "").trim().replace ("  ", " ");
    }

    /** "Artist feat. X", "A & B", "A, B", "A x B" -> "Artist" / "A" */
    juce::String mainArtist (const juce::String& a)
    {
        juce::String s = a;
        for (auto sep : { " feat. ", " feat ", " ft. ", " ft ", " featuring ", " Feat. ", " Ft. ", " & ", ", ", " x ", " X ", " vs ", " vs. ", " and " })
            if (s.contains (sep)) s = s.upToFirstOccurrenceOf (sep, false, false);
        return s.trim();
    }

    juce::String creditOf (const juce::var& rec)
    {
        juce::String s;
        if (auto* ac = rec["artist-credit"].getArray())
            for (auto& c : *ac) s << c["name"].toString() << c["joinphrase"].toString();
        return s.trim();
    }

    double lengthScore (double ours, double theirsMs)
    {
        if (ours <= 0 || theirsMs <= 0) return 0.5;
        const double d = std::abs (ours - theirsMs / 1000.0);
        return d <= 3 ? 1.0 : d <= 10 ? 0.7 : d <= 30 ? 0.3 : 0.0;
    }

    /** The release to call "the album": official first, then album > EP / single > the rest, no compilations / DJ mixes, then oldest. */
    juce::var pickRelease (const juce::var& rec)
    {
        juce::var best;
        double bestScore = -1e9;
        if (auto* rels = rec["releases"].getArray())
            for (auto& r : *rels)
            {
                double s = 0;
                if (r["status"].toString() == "Official") s += 3;
                const auto rg = r["release-group"];
                const auto type = rg["primary-type"].toString();
                s += type == "Album" ? 2.0 : (type == "EP" || type == "Single") ? 1.5 : 0.0;
                if (auto* sec = rg["secondary-types"].getArray())
                    for (auto& t : *sec)
                        if (t.toString() == "Compilation" || t.toString() == "DJ-mix" || t.toString() == "Mixtape/Street") s -= 3;
                const auto date = r["date"].toString();
                if (date.isNotEmpty()) s += 0.5 - date.substring (0, 4).getIntValue() / 10000.0;   // older wins a tie
                if (s > bestScore) { bestScore = s; best = r; }
            }
        return best;
    }

    juce::var search (const juce::String& query, juce::String& error)
    {
        const juce::String url = "https://musicbrainz.org/ws/2/recording?query=" + juce::URL::addEscapeChars (query, true) + "&fmt=json&limit=15";
        for (int attempt = 0; attempt < 3; ++attempt)
        {
            waitTurn();
            int status = 0;
            juce::MemoryBlock mb;
            if (! httpGet (url, "application/json", status, mb)) { error = "No connection to musicbrainz.org"; juce::Thread::sleep (1500); continue; }
            const auto body = mb.toString();
            if (status == 503 || status == 429) { error = "MusicBrainz is busy"; juce::Thread::sleep (2500); continue; }
            if (status != 200) { error = "MusicBrainz answered " + juce::String (status); return {}; }
            error = {};
            return juce::JSON::parse (body);
        }
        return {};
    }
}

juce::String normalise (const juce::String& in)
{
    auto s = in.toLowerCase().replace ("&", " and ");
    juce::String out;
    for (auto c : s) out << (juce::CharacterFunctions::isLetterOrDigit (c) ? juce::String::charToString (c) : juce::String (" "));
    while (out.contains ("  ")) out = out.replace ("  ", " ");
    return out.trim();
}

juce::String cleanTitle (const juce::String& in)
{
    auto s = in.trim();
    // leading track number: "01 ", "01. ", "01 - "
    int i = 0;
    while (i < s.length() && juce::CharacterFunctions::isDigit (s[i])) ++i;
    if (i > 0 && i <= 3 && i < s.length() && (s[i] == ' ' || s[i] == '.' || s[i] == '-' || s[i] == '_'))
        s = s.substring (i).trimCharactersAtStart (" .-_");
    // bracket groups: remixes are different recordings and stay; mix names / download noise go
    juce::String out;
    for (int p = 0; p < s.length();)
    {
        const auto c = s[p];
        if (c == '(' || c == '[')
        {
            const juce::juce_wchar close = c == '(' ? ')' : ']';
            const int e = s.indexOfChar (p + 1, close);
            if (e > p)
            {
                const auto inner = s.substring (p + 1, e).toLowerCase();
                const bool keep = inner.contains ("remix") || inner.contains ("rmx") || inner.contains ("bootleg") || inner.contains ("rework")
                                  || inner.contains ("vip") || inner.contains ("flip") || inner.contains ("dub");
                if (keep) out << s.substring (p, e + 1);
                p = e + 1;
                continue;
            }
        }
        out << juce::String::charToString (c);
        ++p;
    }
    for (auto f : { " feat. ", " feat ", " ft. ", " ft ", " Feat. ", " Ft. ", " featuring " })
        if (out.contains (f)) out = out.upToFirstOccurrenceOf (f, false, false);
    return out.replace ("_", " ").trim();
}

double similarity (const juce::String& a, const juce::String& b)
{
    auto A = juce::StringArray::fromTokens (normalise (a), " ", {}), B = juce::StringArray::fromTokens (normalise (b), " ", {});
    A.removeEmptyStrings(); B.removeEmptyStrings();
    if (A.isEmpty() || B.isEmpty()) return 0.0;
    std::multiset<juce::String> bs (B.begin(), B.end());
    int common = 0;
    for (auto& w : A)
        if (auto it = bs.find (w); it != bs.end()) { ++common; bs.erase (it); }
    return 2.0 * common / (double) (A.size() + B.size());
}

Result pickBest (const juce::var& response, const TrackInfo& t)
{
    Result best;
    best.file = t.file; best.oldTitle = t.title; best.oldArtist = t.artist; best.oldAlbum = t.album;
    double bestConf = -1;
    const auto ourTitle = cleanTitle (t.title);
    const auto ourArtist = t.artist.trim();
    if (auto* recs = response["recordings"].getArray())
        for (auto& rec : *recs)
        {
            const auto theirTitle = rec["title"].toString();
            const auto credit = creditOf (rec);
            const double titleSim = juce::jmax (similarity (ourTitle, cleanTitle (theirTitle)), similarity (t.title, theirTitle));
            const double len = lengthScore (t.duration, (double) rec["length"]);
            const double mb = juce::jlimit (0.0, 1.0, (double) rec["score"] / 100.0);
            double conf;
            if (ourArtist.isNotEmpty())
            {
                double artistSim = juce::jmax (similarity (ourArtist, credit), similarity (mainArtist (ourArtist), mainArtist (credit)));
                const auto nc = normalise (credit), na = normalise (mainArtist (ourArtist));
                if (na.isNotEmpty() && (" " + nc + " ").contains (" " + na + " ")) artistSim = juce::jmax (artistSim, 0.9);
                conf = 0.45 * titleSim + 0.35 * artistSim + 0.12 * len + 0.08 * mb;
            }
            else conf = 0.6 * titleSim + 0.25 * len + 0.15 * mb;
            if (rec["releases"].getArray() == nullptr) conf -= 0.05;   // nothing to take an album / cover from
            if (conf > bestConf)
            {
                bestConf = conf;
                best.title = theirTitle;
                best.artist = credit;
                best.recordingId = rec["id"].toString();
                best.year = rec["first-release-date"].toString().substring (0, 4);
                const auto rel = pickRelease (rec);
                best.album = rel["title"].toString();
                best.releaseId = rel["id"].toString();
                best.releaseGroupId = rel["release-group"]["id"].toString();
                if (best.year.isEmpty()) best.year = rel["date"].toString().substring (0, 4);
            }
        }
    best.confidence = (int) std::lround (juce::jlimit (0.0, 1.0, bestConf) * 100.0);
    best.found = bestConf >= 0.6;
    if (! best.found) { best.title = {}; best.artist = {}; best.album = {}; best.year = {}; best.releaseId = {}; best.releaseGroupId = {}; }
    return best;
}

Result lookup (const TrackInfo& t)
{
    const auto title = cleanTitle (t.title);
    const auto artist = mainArtist (t.artist);
    juce::String error;
    Result r;
    auto attempt = [&] (const juce::String& q)
    {
        const auto resp = search (q, error);
        auto res = pickBest (resp, t);
        if (res.found && res.confidence > r.confidence) r = res;
        else if (! r.found && res.confidence >= r.confidence) r = res;
    };
    if (words (title).isEmpty()) { r.file = t.file; r.oldTitle = t.title; r.oldArtist = t.artist; r.oldAlbum = t.album; return r; }
    if (artist.isNotEmpty()) attempt ("recording:\"" + words (title) + "\" AND artist:\"" + words (artist) + "\"");
    else attempt ("recording:\"" + words (title) + "\"");
    if ((! r.found || r.confidence < 80) && error.isEmpty())   // looser: words in any order, artist anywhere in the credit
        attempt ("recording:(" + words (title) + ")" + (artist.isNotEmpty() ? " AND artist:(" + words (artist) + ")" : juce::String()));
    r.file = t.file; r.oldTitle = t.title; r.oldArtist = t.artist; r.oldAlbum = t.album;
    if (! r.found) r.error = error;
    return r;
}

bool fetchCover (const Result& r, const juce::File& dest)
{
    juce::StringArray urls;
    if (r.releaseId.isNotEmpty()) urls.add ("https://coverartarchive.org/release/" + r.releaseId + "/front-500");
    if (r.releaseGroupId.isNotEmpty()) urls.add ("https://coverartarchive.org/release-group/" + r.releaseGroupId + "/front-500");
    for (auto& u : urls)
    {
        int status = 0;
        juce::MemoryBlock mb;
        if (! httpGet (u, "image/*", status, mb) || status != 200) continue;
        if (mb.getSize() < 100) continue;
        if (! juce::ImageFileFormat::loadFrom (mb.getData(), mb.getSize()).isValid()) continue;
        dest.getParentDirectory().createDirectory();
        if (dest.replaceWithData (mb.getData(), mb.getSize())) return true;
    }
    return false;
}
}
