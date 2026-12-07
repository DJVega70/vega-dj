#include "LibraryTools.h"
#include <juce_cryptography/juce_cryptography.h>
#include <map>

namespace tools
{
namespace
{
    juce::String norm (juce::String s)
    {
        s = s.toLowerCase().replace ("(original mix)", "").replace ("(extended mix)", "").replace ("(mix)", "");
        juce::String o;
        for (auto c : s) if (juce::CharacterFunctions::isLetterOrDigit (c)) o << c;
        return o;
    }
    juce::String songKey (const juce::String& artist, const juce::String& title)
    {
        const auto a = norm (artist), t = norm (title);
        return a.isEmpty() || t.isEmpty() ? juce::String() : a + "|" + t;
    }
    /** title / artist from the library (tags), or "Artist - Title" in the file name */
    void tagsOf (Library& lib, const juce::File& f, juce::String& artist, juce::String& title)
    {
        const auto info = lib.infoFor (f);
        artist = info.artist; title = info.title;
        if (artist.isEmpty() || title.isEmpty() || title == f.getFileNameWithoutExtension())
        {
            const auto base = f.getFileNameWithoutExtension();
            const int dash = base.indexOf (" - ");
            if (dash > 0)
            {
                auto a = base.substring (0, dash).trim();
                while (a.isNotEmpty() && (juce::CharacterFunctions::isDigit (a[0]) || a[0] == '.' || a[0] == ' ' || a[0] == '_')) a = a.substring (1);   // "01 Artist"
                if (artist.isEmpty()) artist = a;
                if (title.isEmpty() || title == base) title = base.substring (dash + 3).trim();
            }
        }
    }
    juce::String hashOf (const juce::File& f, std::map<juce::String, juce::String>& cache)
    {
        const auto k = f.getFullPathName();
        if (auto it = cache.find (k); it != cache.end()) return it->second;
        return cache[k] = juce::SHA256 (f).toHexString();
    }
    bool skipPath (const juce::File& f)
    {
        const auto p = f.getFullPathName();
        return p.contains ("PIONEER") || p.contains ("_Duplicates removed");
    }
    juce::String clean (juce::String s)
    {
        for (auto c : juce::String ("\\/:*?\"<>|")) s = s.replaceCharacter (c, '_');
        s = s.trim();
        while (s.endsWithChar ('.')) s = s.dropLastCharacters (1);
        return s.isEmpty() ? juce::String ("Unknown Artist") : s.substring (0, 80);
    }
}

juce::String setAside (const juce::File& f, bool& ok)
{
    ok = false;
    if (f.isOnHardDisk() && ! f.isOnRemovableDrive() && f.moveToTrash()) { ok = true; return "Recycle Bin"; }
    auto dir = f.getParentDirectory().getChildFile ("_Duplicates removed");
    dir.createDirectory();
    auto dest = dir.getNonexistentChildFile (f.getFileNameWithoutExtension(), f.getFileExtension(), false);
    ok = f.moveFileTo (dest);
    return dest.getFullPathName();
}

// =====================================================================  import
ImportPlan planImport (Library& lib, std::vector<TrackInfo> tracks, const juce::File& from, const juce::File& to, bool byArtist, bool upgrade, int mp3Min, int aacMin, Progress progress)
{
    ImportPlan plan;
    plan.from = from; plan.to = to; plan.byArtist = byArtist;

    // what you already have: by size (for identical files) and by song
    struct Have { juce::File file; double seconds = -1; double rank = -2; };
    std::map<juce::int64, std::vector<juce::File>> bySize;
    std::map<juce::String, std::vector<Have>> bySong;
    std::map<juce::String, juce::String> hashes;
    for (size_t i = 0; i < tracks.size(); ++i)
    {
        const auto& t = tracks[i];
        if (t.file.isAChildOf (from) || skipPath (t.file)) continue;
        if (progress && i % 200 == 0 && ! progress (0.2 * i / juce::jmax ((size_t) 1, tracks.size()), "Looking at your library...")) return plan;
        bySize[t.size > 0 ? t.size : t.file.getSize()].push_back (t.file);
        juce::String a, ti; tagsOf (lib, t.file, a, ti);
        if (const auto k = songKey (a, ti); k.isNotEmpty()) bySong[k].push_back ({ t.file, t.duration > 0 ? t.duration : -1.0 });
    }

    // the files to bring in, best versions first
    struct Cand { juce::File f; quality::Info q; juce::String key, artist; };
    std::vector<Cand> cands;
    juce::Array<juce::File> found;
    for (const auto& e : juce::RangedDirectoryIterator (from, true, "*", juce::File::findFiles))
        if (Library::isAudioFile (e.getFile()) || e.getFile().hasFileExtension ("opus;ape;wv;dsf;dff;alac;mp4"))
            if (! skipPath (e.getFile())) found.add (e.getFile());
    for (int i = 0; i < found.size(); ++i)
    {
        if (progress && ! progress (0.2 + 0.6 * i / juce::jmax (1, found.size()), found[i].getFileName())) return plan;
        Cand c { found[i], quality::probe (found[i]), {}, {} };
        juce::String t; tagsOf (lib, c.f, c.artist, t);
        c.key = songKey (c.artist, t);
        cands.push_back (c);
    }
    std::stable_sort (cands.begin(), cands.end(), [] (const Cand& a, const Cand& b) { return a.q.rank() > b.q.rank(); });

    std::map<juce::String, bool> planned;
    for (size_t i = 0; i < cands.size(); ++i)
    {
        auto& c = cands[i];
        if (progress && ! progress (0.8 + 0.2 * i / juce::jmax ((size_t) 1, cands.size()), c.f.getFileName())) return plan;
        ImportItem it;
        it.source = c.f; it.q = c.q; it.artist = c.artist;
        if (! quality::allowed (c.q, c.f, mp3Min, aacMin, it.why)) { it.result = ImportItem::rejected; plan.items.push_back (it); continue; }

        // 1. byte-identical to something you have (or something earlier in this import)
        juce::File same;
        if (auto s = bySize.find (c.f.getSize()); s != bySize.end())
        {
            const auto h = hashOf (c.f, hashes);
            for (auto& o : s->second) if (hashOf (o, hashes) == h) { same = o; break; }
        }
        if (same != juce::File()) { it.result = ImportItem::duplicate; it.why = "identical to " + same.getFullPathName(); plan.items.push_back (it); continue; }

        // 2. the same song (artist + title, lengths within 2 s)
        Have* have = nullptr;
        if (c.key.isNotEmpty())
            if (auto s = bySong.find (c.key); s != bySong.end())
                for (auto& o : s->second)
                {
                    if (o.rank < -1.5) { const auto oq = quality::probe (o.file); o.rank = oq.rank(); if (o.seconds <= 0) o.seconds = oq.seconds; }
                    if (c.q.seconds <= 0 || o.seconds <= 0 || std::abs (c.q.seconds - o.seconds) <= 2.0) { have = &o; break; }
                }
        if (have != nullptr)
        {
            const auto haveLabel = quality::probe (have->file).label();
            if (c.q.rank() <= have->rank)
            {
                it.result = ImportItem::duplicate; it.why = "you have it as " + haveLabel + ": " + have->file.getFullPathName();
                plan.items.push_back (it); continue;
            }
            it.replaces = have->file;
            it.result = upgrade ? ImportItem::upgrade : ImportItem::better;
            it.why = (upgrade ? "replaces your " : "better than your ") + haveLabel + " copy: " + have->file.getFullPathName();
            if (! upgrade) { plan.items.push_back (it); continue; }
        }
        else it.result = ImportItem::import;

        plan.items.push_back (it);

        // later copies of the same file / song in this import are duplicates of this one
        bySize[c.f.getSize()].push_back (c.f);
        if (c.key.isNotEmpty())
        {
            auto& v = bySong[c.key];
            if (have != nullptr) v.erase (std::remove_if (v.begin(), v.end(), [&] (const Have& h) { return h.file == it.replaces; }), v.end());
            v.push_back ({ c.f, c.q.seconds, c.q.rank() });
        }
    }
    juce::ignoreUnused (planned, byArtist, to);
    assignDestinations (plan, upgrade);
    return plan;
}

void assignDestinations (ImportPlan& plan, bool upgrade)
{
    std::map<juce::String, bool> planned;
    for (auto& it : plan.items)
    {
        if (it.result == ImportItem::upgrade || it.result == ImportItem::better)
        {
            it.result = upgrade ? ImportItem::upgrade : ImportItem::better;
            const auto rest = it.why.fromFirstOccurrenceOf (" copy: ", false, false);
            const auto lab = it.why.fromFirstOccurrenceOf ("your ", false, false).upToFirstOccurrenceOf (" copy: ", false, false);
            it.why = (upgrade ? "replaces your " : "better than your ") + lab + " copy: " + rest;
        }
        it.dest = juce::File();
        if (it.result != ImportItem::import && it.result != ImportItem::upgrade) continue;
        juce::File dir = plan.to;
        if (plan.byArtist) dir = plan.to.getChildFile (clean (it.artist));
        else
        {
            const auto rel = it.source.getParentDirectory().getRelativePathFrom (plan.from);
            if (rel.isNotEmpty() && rel != ".") dir = plan.to.getChildFile (rel);
        }
        auto dest = dir.getChildFile (it.source.getFileName());
        for (int k = 2; dest.exists() || planned.count (dest.getFullPathName()); ++k)
            dest = dir.getChildFile (it.source.getFileNameWithoutExtension() + " (" + juce::String (k) + ")" + it.source.getFileExtension());
        planned[dest.getFullPathName()] = true;
        it.dest = dest;
    }
}

ImportResult runImport (const ImportPlan& plan, Progress progress)
{
    ImportResult r;
    int done = 0, todo = 0;
    for (auto& it : plan.items) todo += (it.result == ImportItem::import || it.result == ImportItem::upgrade);
    for (auto& it : plan.items)
    {
        if (it.result != ImportItem::import && it.result != ImportItem::upgrade) continue;
        if (progress && ! progress ((double) done / juce::jmax (1, todo), "Copying " + it.source.getFileName())) break;
        ++done;
        it.dest.getParentDirectory().createDirectory();
        if (! it.source.copyFileTo (it.dest)) { r.errors.add ("Couldn't copy " + it.source.getFullPathName() + " (disk full?)"); continue; }
        if (it.result == ImportItem::upgrade && it.replaces.existsAsFile())
        {
            bool ok = false;
            const auto where = setAside (it.replaces, ok);
            if (! ok) r.errors.add ("Imported " + it.dest.getFileName() + " but couldn't remove " + it.replaces.getFullPathName());
            r.relinks.push_back ({ it.replaces, it.dest, false });   // different encode: cues may not line up, so they stay behind
            ++r.upgraded;
            juce::ignoreUnused (where);
        }
        else ++r.imported;
    }
    return r;
}

// =====================================================================  duplicates
std::vector<DupGroup> planDuplicates (Library& lib, std::vector<TrackInfo> tracks, bool sameSong, Progress progress)
{
    std::vector<DupGroup> out;
    std::map<juce::String, bool> removed;
    auto score = [&] (const juce::File& f, bool quality, const quality::Info* q)
    {
        double s = 0;
        s += 100000.0 * juce::jmin (1, lib.playlistUses (f)) + 10.0 * lib.playlistUses (f);
        if (lib.hasCues (f)) s += 50000;
        if (lib.isAnalysed (f)) s += 10000;
        if (quality && q != nullptr) s += juce::jmin (6000.0, q->rank() > 99999 ? 5000.0 + (q->rank() - 100000) / 10.0 : q->rank());
        const auto name = f.getFileNameWithoutExtension().toLowerCase();
        if (name.endsWith (" - copy") || name.endsWith (" copy") || (name.endsWithChar (')') && name.fromLastOccurrenceOf ("(", false, false).dropLastCharacters (1).containsOnly ("0123456789"))) s -= 800;
        const auto dir = f.getParentDirectory().getFullPathName().toLowerCase();
        if (dir.contains ("download") || dir.contains ("\\temp") || dir.contains ("/tmp")) s -= 400;
        s -= f.getFullPathName().length() * 0.01;
        s += (juce::Time::getCurrentTime() - f.getCreationTime()).inDays() * 0.0001;
        return s;
    };
    auto why = [&] (const juce::File& f, bool quality, const quality::Info* q)
    {
        juce::StringArray w;
        if (lib.playlistUses (f) > 0) w.add ("in your playlists");
        if (lib.hasCues (f)) w.add ("has cues");
        if (quality && q != nullptr) w.add (q->label());
        return w.joinIntoString (", ");
    };

    // identical files: same size, then same SHA-256
    std::map<juce::int64, std::vector<juce::File>> bySize;
    for (auto& t : tracks) if (! skipPath (t.file)) { const auto sz = t.size > 0 ? t.size : t.file.getSize(); if (sz > 0) bySize[sz].push_back (t.file); }
    int todo = 0, done = 0;
    for (auto& [sz, v] : bySize) if (v.size() > 1) todo += (int) v.size();
    std::map<juce::String, juce::String> hashes;
    for (auto& [sz, v] : bySize)
    {
        if (v.size() < 2) continue;
        std::map<juce::String, std::vector<juce::File>> byHash;
        for (auto& f : v)
        {
            if (progress && ! progress (0.7 * done++ / juce::jmax (1, todo), "Comparing " + f.getFileName())) return out;
            byHash[hashOf (f, hashes)].push_back (f);
        }
        for (auto& [h, files] : byHash)
        {
            if (files.size() < 2) continue;
            auto ranked = files;
            std::sort (ranked.begin(), ranked.end(), [&] (const juce::File& a, const juce::File& b) { return score (a, false, nullptr) > score (b, false, nullptr); });
            DupGroup g;
            g.identical = true; g.keep = ranked[0]; g.keepWhy = why (g.keep, false, nullptr);
            for (size_t i = 1; i < ranked.size(); ++i) { g.remove.push_back (ranked[i]); g.bytes += ranked[i].getSize(); removed[ranked[i].getFullPathName()] = true; }
            out.push_back (g);
        }
    }
    if (! sameSong) return out;

    // same song in different files: same artist + title, lengths within 2 s (an extended mix isn't the radio edit)
    struct S { juce::File f; quality::Info q; };
    std::map<juce::String, std::vector<S>> songs;
    for (size_t i = 0; i < tracks.size(); ++i)
    {
        const auto& t = tracks[i];
        if (skipPath (t.file) || removed.count (t.file.getFullPathName())) continue;
        juce::String a, ti; tagsOf (lib, t.file, a, ti);
        const auto k = songKey (a, ti);
        if (k.isNotEmpty()) songs[k].push_back ({ t.file, {} });
    }
    int n = 0;
    for (auto& [k, v] : songs)
    {
        if (progress && ! progress (0.7 + 0.3 * n++ / juce::jmax ((size_t) 1, songs.size()), "Checking songs...")) return out;
        if (v.size() < 2) continue;
        for (auto& s : v) s.q = quality::probe (s.f);
        v.erase (std::remove_if (v.begin(), v.end(), [] (const S& s) { return ! s.q.ok || s.q.seconds <= 0; }), v.end());
        std::sort (v.begin(), v.end(), [] (const S& a, const S& b) { return a.q.seconds < b.q.seconds; });
        for (size_t i = 0; i < v.size();)
        {
            size_t j = i + 1;
            while (j < v.size() && v[j].q.seconds - v[j - 1].q.seconds <= 2.0) ++j;
            if (j - i > 1)
            {
                std::vector<S> run (v.begin() + (long) i, v.begin() + (long) j);
                std::sort (run.begin(), run.end(), [&] (const S& a, const S& b) { return score (a.f, true, &a.q) > score (b.f, true, &b.q); });
                DupGroup g;
                g.identical = false; g.keep = run[0].f; g.keepWhy = why (g.keep, true, &run[0].q);
                for (size_t r = 1; r < run.size(); ++r) { g.remove.push_back (run[r].f); g.bytes += run[r].f.getSize(); }
                out.push_back (g);
            }
            i = j;
        }
    }
    return out;
}

RemoveResult removeDuplicates (const std::vector<DupGroup>& groups, Progress progress)
{
    RemoveResult r;
    int todo = 0, done = 0;
    for (auto& g : groups) todo += (int) g.remove.size();
    for (auto& g : groups)
        for (auto& f : g.remove)
        {
            if (progress && ! progress ((double) done++ / juce::jmax (1, todo), f.getFileName())) return r;
            if (! f.existsAsFile()) continue;
            const auto size = f.getSize();
            bool ok = false;
            const auto where = setAside (f, ok);
            if (! ok) { r.errors.add ("Couldn't remove " + f.getFullPathName()); continue; }
            if (where == "Recycle Bin") r.usedTrash = true; else r.movedTo.addIfNotAlreadyThere (juce::File (where).getParentDirectory().getFullPathName());
            ++r.removed; r.bytes += size;
            r.relinks.push_back ({ f, g.keep, g.identical });
        }
    return r;
}
}
