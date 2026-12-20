/// @file
/// @brief Tests for the audio viewers' reading side (castlemist/extract/audio_view.h)
///        over the hand-built files of audio_view_fixture.h: the bank index's
///        languages and bank numbers, a bank's slots, one sound, a sound script's
///        sounds, triggers, handlers, references and properties, and the light
///        opening of a script.

#include "test_framework.h"

#include "audio_view_fixture.h"

#include "castlemist/extract/audio_view.h"
#include "castlemist/native/gw2_audio.hpp"

#include <nlohmann/json.hpp>

#include <chrono>
#include <thread>

using namespace audio_fixture;

namespace {

const ex::ScriptField* find_field(const std::vector<ex::ScriptField>& fields, const char* name) {
    for (const ex::ScriptField& f : fields)
        if (f.name == name) return &f;
    return nullptr;
}

bool near(float a, float b) { return a > b - 1e-4f && a < b + 1e-4f; }

} // namespace

// ----------------------------------------------------------------- bank index --

CM_TEST(audio_view, a_bank_index_lists_every_language_and_bank_number) {
    const std::vector<uint8_t> file = sample_bank_index();
    const ex::BankIndexView v = ex::read_bank_index(file.data(), file.size());
    CHECK(v.ok);
    CHECK_EQ(v.pointerSize, 8);
    CHECK_EQ(v.languages.size(), size_t(8));
    if (v.languages.size() != 8) return;

    CHECK_EQ(v.languages[0].name, std::string("English"));
    CHECK_EQ(v.languages[2].name, std::string("French"));
    CHECK_EQ(v.languages[5].name, std::string("Chinese"));
    CHECK(v.languages[5].named);
    // Castlemist has no name for slots past the game's six languages.
    CHECK_EQ(v.languages[6].name, std::string("Language 6"));
    CHECK_FALSE(v.languages[6].named);

    CHECK_EQ(v.languages[0].banks.size(), size_t(4));
    CHECK_EQ(v.languages[0].filled, 3u);
    CHECK_EQ(v.languages[2].filled, 2u);
    CHECK_EQ(v.languages[1].filled, 0u);
    CHECK_EQ(v.bankSlots, 4u);
    // Every bank number some language names: English has 0, 1, 3 and French 0, 2.
    CHECK_EQ(v.used.size(), size_t(4));
    CHECK_EQ(v.bank_file(0, 1), 6101u);
    CHECK_EQ(v.bank_file(0, 2), 0u);
    CHECK_EQ(v.bank_file(2, 2), 7102u);
    CHECK_EQ(v.bank_file(2, 3), 0u);    // past the language's list
    CHECK_EQ(v.bank_file(9, 0), 0u);    // no such language

    // A number only one language names is still a bank of the index.
    const std::vector<uint8_t> sparse = bank_index({{0, 0, 5000}, {0, 5001}});
    const ex::BankIndexView s = ex::read_bank_index(sparse.data(), sparse.size());
    CHECK(s.ok);
    CHECK_EQ(s.used.size(), size_t(2));
    if (s.used.size() == 2) {
        CHECK_EQ(s.used[0], 1u);
        CHECK_EQ(s.used[1], 2u);
    }
}

CM_TEST(audio_view, a_bank_index_that_does_not_read_says_why) {
    const ex::BankIndexView none = ex::read_bank_index(nullptr, 0);
    CHECK_FALSE(none.ok);
    CHECK_FALSE(none.error.empty());

    const std::vector<uint8_t> script = sample_script();
    const ex::BankIndexView other = ex::read_bank_index(script.data(), script.size());
    CHECK_FALSE(other.ok);

    // One language's list outside the chunk: that language says so, the others read.
    const std::vector<uint8_t> broken = bank_index({{6100}, {6200, 6201}}, 1);
    const ex::BankIndexView v = ex::read_bank_index(broken.data(), broken.size());
    CHECK(v.ok);
    CHECK_EQ(v.languages.size(), size_t(2));
    if (v.languages.size() != 2) return;
    CHECK(v.languages[0].error.empty());
    CHECK_EQ(v.languages[0].filled, 1u);
    CHECK(v.languages[1].error.find("outside its BIDX chunk") != std::string::npos);
    CHECK(v.languages[1].banks.empty());
    CHECK_EQ(v.used.size(), size_t(1));
}

// ----------------------------------------------------------------- voice bank --

CM_TEST(audio_view, a_bank_lists_its_filled_slots_with_what_each_holds) {
    const std::vector<uint8_t> file = sample_bank();
    const ex::BankView v = ex::read_bank(file.data(), file.size());
    CHECK(v.ok);
    CHECK_EQ(v.version, 2u);
    CHECK_EQ(v.slots, 5u);
    CHECK_EQ(v.sounds.size(), size_t(4));   // the empty slot is not a sound
    CHECK_EQ(v.playable, 2u);
    CHECK_EQ(v.encrypted, 1u);
    if (v.sounds.size() != 4) return;

    const ex::BankSound& a = v.sounds[0];
    CHECK_EQ(a.slot, 0u);
    CHECK_EQ(a.voiceId, 120u);
    CHECK(a.state == ex::BankSoundState::Playable);
    CHECK_EQ(a.codec, std::string("MP3"));
    CHECK(near(a.length, 2.0f));            // 2.5 s stored, 0.5 s offset
    CHECK_EQ(a.size, mp3(3).size());
    CHECK(a.status.empty());
    // The span is the audio file itself.
    CHECK(a.offset + a.size <= file.size());
    if (a.offset + a.size <= file.size())
        CHECK(std::vector<uint8_t>(file.begin() + a.offset, file.begin() + a.offset + a.size) == mp3(3));

    const ex::BankSound& b = v.sounds[1];
    CHECK_EQ(b.voiceId, 121u);
    CHECK(b.state == ex::BankSoundState::Encrypted);
    CHECK(b.codec.empty());
    CHECK_EQ(b.size, size_t(2000));
    CHECK_EQ(b.status, std::string(castlemist::audio::kLikelyEncrypted));

    CHECK_EQ(v.sounds[2].slot, 3u);
    CHECK_EQ(v.sounds[2].voiceId, 123u);
    CHECK(near(v.sounds[2].length, 1.25f));

    const ex::BankSound& d = v.sounds[3];
    CHECK(d.state == ex::BankSoundState::Unreadable);
    CHECK(d.status.rfind("unreadable", 0) == 0);

    const ex::BankView bad = ex::read_bank(file.data(), 20);
    CHECK_FALSE(bad.ok);
    CHECK_FALSE(bad.error.empty());
}

// ---------------------------------------------------------------------- sound --

CM_TEST(audio_view, a_sound_file_gives_its_audio_and_its_stored_length) {
    const std::vector<uint8_t> file = asnd(mp3(4), 3.0f, 1.0f);
    std::vector<uint8_t> audio;
    const ex::SoundFileInfo i = ex::read_sound_file(file.data(), file.size(), &audio);
    CHECK(i.found);
    CHECK(i.playable);
    CHECK_EQ(i.codec, std::string("MP3"));
    CHECK(near(i.length, 2.0f));
    CHECK_EQ(i.channels, 2u);
    CHECK_EQ(i.size, mp3(4).size());
    CHECK(audio == mp3(4));
    CHECK(i.status.empty());

    // A bare audio file is one sound too; it does not say how long it is.
    const std::vector<uint8_t> bare = mp3(4);
    const ex::SoundFileInfo b = ex::read_sound_file(bare.data(), bare.size(), &audio);
    CHECK(b.found);
    CHECK(b.playable);
    CHECK(near(b.length, 0.0f));
    CHECK(audio == bare);

    // An ASND whose data is no audio stream: listed with why, nothing to play.
    const std::vector<uint8_t> locked = asnd(cipher(2000, 3), 1.5f);
    const ex::SoundFileInfo l = ex::read_sound_file(locked.data(), locked.size(), &audio);
    CHECK_FALSE(l.found);
    CHECK_FALSE(l.playable);
    CHECK_EQ(l.status, std::string(castlemist::audio::kLikelyEncrypted));
    CHECK(audio.empty());
    CHECK(near(l.length, 1.5f));

    const std::vector<uint8_t> junk(40, 0x22);
    const ex::SoundFileInfo j = ex::read_sound_file(junk.data(), junk.size(), &audio);
    CHECK_FALSE(j.found);
    CHECK_FALSE(j.status.empty());
    CHECK_FALSE(ex::read_sound_file(nullptr, 0).found);
}

// --------------------------------------------------------------- sound script --

CM_TEST(audio_view, a_script_names_every_sound_with_its_files_volume_and_pitch) {
    const ex::SoundScriptView v = ex::read_sound_script(sample_script(), scriptTemplate());
    CHECK(v.ok);
    CHECK_EQ(v.version, 33);
    CHECK_EQ(v.pointerSize, 4);
    CHECK_EQ(v.rootType, std::string("ScriptFileDataV33"));
    CHECK(near(v.volume, 0.7f));
    CHECK_EQ(v.sounds.size(), size_t(3));
    CHECK_EQ(v.fileCount, size_t(3));
    if (v.sounds.size() != 3) return;

    const ex::ScriptSound& death = v.sounds[0];
    CHECK_EQ(death.label, std::string("death"));
    CHECK_EQ(death.categoryLabel, std::string("voicegut"));
    CHECK_EQ(death.files.size(), size_t(2));
    if (death.files.size() == 2) {
        CHECK_EQ(death.files[0].fileId, 101u);
        CHECK_EQ(death.files[1].fileId, 102u);
    }
    CHECK_EQ(death.volume.type, 1);              // random
    CHECK(near(death.volume.lo, 0.35f));
    CHECK(near(death.volume.hi, 1.0f));
    CHECK_EQ(death.pitch.type, 0);
    CHECK(near(death.pitch.lo, 1.0f));
    CHECK(near(death.pitch.hi, 1.0f));
    CHECK_EQ(death.flags, 0x18u);

    const ex::ScriptSound& fidget = v.sounds[1];
    CHECK_EQ(fidget.label, std::string("fidget"));
    CHECK_EQ(fidget.files.size(), size_t(1));
    if (fidget.files.size() == 1) {
        CHECK_EQ(fidget.files[0].fileId, 103u);
        CHECK(near(fidget.files[0].weight, 0.5f));
        CHECK(near(fidget.files[0].volume, 0.8f));
        CHECK_EQ(fidget.files[0].languageLabel, std::string("en"));
        CHECK_EQ(fidget.files[0].conditionLabel, std::string("wet"));
    }
    CHECK(near(fidget.volume.lo, 0.2f));
    CHECK_EQ(fidget.pitch.type, 1);
    CHECK(near(fidget.pitch.lo, 0.9f));
    CHECK(near(fidget.pitch.hi, 1.15f));
    CHECK_EQ(fidget.loopCount, 3u);
    CHECK_EQ(fidget.flags, 0x818u);
    CHECK_EQ(fidget.fileIterateMode, 2);
    CHECK_EQ(fidget.loopMode, 1);
    CHECK(near(fidget.fadeIn, 0.1f));
    CHECK(near(fidget.fadeOut, 0.25f));

    const ex::ScriptSound& amb = v.sounds[2];
    CHECK_EQ(amb.label, std::string("ambient"));
    CHECK(amb.files.empty());
    CHECK_EQ(amb.volume.type, 2);                // an envelope
    CHECK_EQ(amb.volume.points, 2);
    CHECK(near(amb.volume.lo, 0.25f));
    CHECK(near(amb.volume.hi, 0.75f));

    // Every field of a sound under its template name; embedded structs flattened.
    const ex::ScriptField* flags = find_field(fidget.fields, "flags");
    CHECK(flags != nullptr);
    if (flags) CHECK_EQ(flags->value, std::string("2072"));
    const ex::ScriptField* name = find_field(fidget.fields, "name");
    CHECK(name != nullptr);
    if (name) CHECK(name->value.rfind("fidget  (0x", 0) == 0);
    const ex::ScriptField* files = find_field(fidget.fields, "fileName");
    CHECK(files != nullptr);
    if (files) {
        CHECK_EQ(files->kind, std::string("array"));
        CHECK_EQ(files->value, std::string("1 entry"));
    }
    const ex::ScriptField* pitchType = find_field(fidget.fields, "pitch.type");
    CHECK(pitchType != nullptr);
    if (pitchType) CHECK_EQ(pitchType->value, std::string("1"));
    const ex::ScriptField* random = find_field(fidget.fields, "pitch.randomParamData");
    CHECK(random != nullptr);
    if (random) CHECK_EQ(random->value, std::string("set"));
    // RangeData has two fields called min: the float, then a byte.
    CHECK(find_field(fidget.fields, "playLength.min") != nullptr);
    CHECK(find_field(fidget.fields, "playLength.min#2") != nullptr);
}

CM_TEST(audio_view, a_script_lists_triggers_handlers_references_and_properties) {
    const ex::SoundScriptView v = ex::read_sound_script(sample_script(), scriptTemplate());
    CHECK(v.ok);
    if (!v.ok) return;

    CHECK_EQ(v.triggers.size(), size_t(2));
    CHECK_EQ(v.markerCount, size_t(2));
    if (v.triggers.size() == 2) {
        CHECK_EQ(v.triggers[0].label, std::string("idle"));
        CHECK_EQ(v.triggers[0].markers.size(), size_t(2));
        if (v.triggers[0].markers.size() == 2) {
            const ex::ScriptMarker& first = v.triggers[0].markers[0];
            CHECK_EQ(first.label, std::string("hdeath"));
            CHECK(near(first.time, 0.5f));
            CHECK_EQ(first.type, 0);
            CHECK_EQ(first.handler, 0);     // the handler named as the cue
            CHECK_EQ(first.sound, -1);
            const ex::ScriptMarker& second = v.triggers[0].markers[1];
            CHECK_EQ(second.label, std::string("fidget"));
            CHECK_EQ(second.endLabel, std::string("stop"));
            CHECK(near(second.time, 1.25f));
            CHECK_EQ(second.type, 2);
            CHECK_EQ(second.handler, -1);
            CHECK_EQ(second.sound, 1);      // a cue that names a sound itself
        }
        CHECK_EQ(v.triggers[1].label, std::string("run"));
        CHECK(v.triggers[1].markers.empty());
    }

    CHECK_EQ(v.handlers.size(), size_t(2));
    if (v.handlers.size() == 2) {
        CHECK_EQ(v.handlers[0].label, std::string("hdeath"));
        CHECK_EQ(v.handlers[0].flags, 1u);
        CHECK_EQ(v.handlers[0].code.size(), size_t(18));
        // The token "death" follows the bytes 04 02 in its code: linked to that sound.
        CHECK_EQ(v.handlers[0].sounds.size(), size_t(1));
        if (!v.handlers[0].sounds.empty()) CHECK_EQ(v.handlers[0].sounds[0], 0);
        CHECK_EQ(v.handlers[1].label, std::string("hnone"));
        CHECK_EQ(v.handlers[1].code.size(), size_t(3));
        CHECK(v.handlers[1].sounds.empty());
    }

    CHECK_EQ(v.references.size(), size_t(1));
    if (!v.references.empty()) {
        CHECK_EQ(v.references[0].label, std::string("subcombat"));
        CHECK_EQ(v.references[0].fileId, 9235u);
    }

    CHECK_EQ(v.properties.size(), size_t(2));
    if (v.properties.size() == 2) {
        CHECK_EQ(v.properties[0].label, std::string("sizelg"));
        CHECK(near(v.properties[0].floatValue, 1.25f));
        CHECK(v.properties[0].tokenLabel.empty());
        CHECK_EQ(v.properties[1].label, std::string("armortype"));
        CHECK_EQ(v.properties[1].tokenLabel, std::string("flesh"));
    }

    // The script's own fields, by their template names.
    const ex::ScriptField* cue = find_field(v.fields, "musicCue");
    CHECK(cue != nullptr);
    if (cue) CHECK(cue->value.rfind("boss  (0x", 0) == 0);
    const ex::ScriptField* flags = find_field(v.fields, "flags");
    CHECK(flags != nullptr);
    if (flags) CHECK_EQ(flags->value, std::string("5"));
    const ex::ScriptField* volume = find_field(v.fields, "volume");
    CHECK(volume != nullptr);
    if (volume) CHECK_EQ(volume->value, std::string("0.7"));
    const ex::ScriptField* sounds = find_field(v.fields, "metaSound");
    CHECK(sounds != nullptr);
    if (sounds) CHECK_EQ(sounds->value, std::string("3 entries"));
    const ex::ScriptField* settings = find_field(v.fields, "audioSettings");
    CHECK(settings != nullptr);
    if (settings) CHECK_EQ(settings->value, std::string("none"));
    CHECK_FALSE(v.audioSettings);
    CHECK(v.playlists.empty());
}

CM_TEST(audio_view, the_global_audio_settings_give_their_music_playlists) {
    const ex::SoundScriptView v = ex::read_sound_script(sample_script(true), scriptTemplate());
    CHECK(v.ok);
    CHECK(v.audioSettings);
    CHECK_EQ(v.sounds.size(), size_t(3));   // the rest of the script reads as before
    const ex::ScriptField* scale = find_field(v.settings, "distanceScale");
    CHECK(scale != nullptr);
    if (scale) CHECK_EQ(scale->value, std::string("2"));
    CHECK_EQ(v.playlists.size(), size_t(1));
    if (v.playlists.size() != 1) return;
    const ex::ScriptPlaylist& p = v.playlists[0];
    CHECK_EQ(p.label, std::string("battle"));
    CHECK_EQ(p.categoryLabel, std::string("music"));
    CHECK_EQ(p.files.size(), size_t(2));
    if (p.files.size() == 2) {
        CHECK_EQ(p.files[0].fileId, 201u);
        CHECK_EQ(p.files[1].fileId, 202u);
        CHECK(near(p.files[1].weight, 2.0f));
        CHECK(near(p.files[1].volume, 0.5f));
    }
    CHECK(near(p.volume, 0.6f));
    CHECK(near(p.fadeIn, 1.5f));
    CHECK(near(p.fadeOut, 2.0f));
    CHECK_EQ(p.iterateMode, 1);
}

CM_TEST(audio_view, a_script_that_does_not_read_says_why) {
    const std::vector<uint8_t> index = sample_bank_index();
    const ex::SoundScriptView other = ex::read_sound_script(index, scriptTemplate());
    CHECK_FALSE(other.ok);
    CHECK_EQ(other.error, std::string("not a sound script"));

    // A version the template has no layout for.
    json t = scriptTemplate();
    t["chunks"]["AMSP"].erase("33");
    t["chunks"]["AMSP"]["12"] = "ScriptFileDataV33";
    const ex::SoundScriptView old = ex::read_sound_script(sample_script(), t);
    CHECK_FALSE(old.ok);
    CHECK(old.error.find("no layout for AMSP version 33") != std::string::npos);
    CHECK_EQ(old.version, 33);

    // A script cut short: an error or what still reads, never a crash.
    std::vector<uint8_t> cut = sample_script();
    cut.resize(cut.size() / 2);
    const ex::SoundScriptView half = ex::read_sound_script(cut, scriptTemplate());
    CHECK(half.ok || !half.error.empty());
}

CM_TEST(audio_view, tokens_print_as_the_engine_prints_them) {
    CHECK_EQ(ex::script_token_label(tok("death")), std::string("death"));
    CHECK_EQ(ex::script_token_label(tok("swoosh02")), std::string("swoosh02"));
    CHECK_EQ(ex::script_token_label(0), std::string());
    CHECK(ex::script_token_is_name(tok("voicegut")));
    CHECK(ex::script_token_is_name(tok("mod2x")));      // one lost character inside
    CHECK_FALSE(ex::script_token_is_name(0));
    CHECK_FALSE(ex::script_token_is_name(5));           // a small number, not a name
    CHECK_FALSE(ex::script_token_is_name(0x0FFFFFFFFFFFFFFFull));   // groups above 26
    CHECK_FALSE(ex::script_token_is_name(1ull | (2ull << 20)));     // letters three groups apart
}

// -------------------------------------------------------------- light opening --

CM_TEST(audio_view, a_script_opens_light_only_inside_a_scope_with_the_viewer_on) {
    CHECK_FALSE(ex::sound_scripts_light());
    {
        const ex::LightSoundScripts scope;
        CHECK_FALSE(ex::sound_scripts_light());   // the viewer is off
    }
    ex::set_sound_script_viewer(true);
    CHECK(ex::sound_script_viewer());
    CHECK_FALSE(ex::sound_scripts_light());       // on, but no scope on this thread
    {
        const ex::LightSoundScripts scope;
        CHECK(ex::sound_scripts_light());
        {
            const ex::LightSoundScripts inner;
            CHECK(ex::sound_scripts_light());
        }
        CHECK(ex::sound_scripts_light());
        // Another thread (the content browser's preview, a tool) is not inside it.
        bool other = true;
        std::thread([&other] { other = ex::sound_scripts_light(); }).join();
        CHECK_FALSE(other);
    }
    CHECK_FALSE(ex::sound_scripts_light());
    ex::set_sound_script_viewer(false);
    CHECK_FALSE(ex::sound_script_viewer());
}

// ------------------------------------------------------ hostile offsets (review) --

namespace {

/// A v33 script (32-bit pointers) whose root names @p count sounds at @p target, a
/// position counted from the start of the AMSP payload; @p extra is a second chunk.
std::vector<uint8_t> script_pointing_at(size_t target, uint32_t count, const std::vector<uint8_t>& extra = {}) {
    Payload p;
    const size_t root = p.alloc(60);
    p.arr(root + 20, count, target);
    if (extra.empty()) return make_packfile("AMSP", {{"AMSP", 33, p.b}});
    return make_packfile("AMSP", {{"AMSP", 33, p.b}, {"XTRA", 0, extra}});
}

/// A sound named "stray" with one file, as a MetaSoundDataV31 laid out alone.
std::vector<uint8_t> stray_sound() {
    Payload p;
    const size_t s = p.alloc(78);
    p.u64(s + 8, tok("stray"));
    const size_t f = p.alloc(28);
    p.file(f + 24, 4242);
    p.arr(s + 16, 1, f);
    return p.b;
}

} // namespace

CM_TEST(audio_view, a_script_pointer_that_leaves_the_chunk_reads_as_nothing) {
    // A backward pointer 2 GB before the field.
    {
        Payload p;
        const size_t root = p.alloc(60);
        p.u32(root + 20, 3);
        p.u32(root + 24, 0x80000000u);
        const ex::SoundScriptView v = ex::read_sound_script(make_packfile("AMSP", {{"AMSP", 33, p.b}}), scriptTemplate());
        CHECK(v.ok);
        CHECK(v.sounds.empty());
    }
    // Back into the packfile's own header, before the chunk's data.
    {
        const ex::SoundScriptView v = ex::read_sound_script(script_pointing_at(static_cast<size_t>(-20), 1), scriptTemplate());
        CHECK(v.ok);
        CHECK(v.sounds.empty());
    }
    // Forward past the end of the file.
    {
        const ex::SoundScriptView v = ex::read_sound_script(script_pointing_at(1u << 20, 1), scriptTemplate());
        CHECK(v.ok);
        CHECK(v.sounds.empty());
    }
    // Into the next chunk: a whole sound sits there, and is still not the script's.
    {
        const std::vector<uint8_t> extra = stray_sound();
        const ex::SoundScriptView v = ex::read_sound_script(script_pointing_at(60 + 16, 1, extra), scriptTemplate());
        CHECK(v.ok);
        CHECK(v.sounds.empty());
        // The same sound inside the chunk reads: the window, not the sound, refused it.
        Payload p;
        const size_t root = p.alloc(60);
        const size_t s = p.alloc(78);
        p.u64(s + 8, tok("stray"));
        const size_t f = p.alloc(28);
        p.file(f + 24, 4242);
        p.arr(s + 16, 1, f);
        p.arr(root + 20, 1, s);
        const ex::SoundScriptView in = ex::read_sound_script(make_packfile("AMSP", {{"AMSP", 33, p.b}}), scriptTemplate());
        CHECK(in.ok);
        CHECK_EQ(in.sounds.size(), size_t(1));
        if (!in.sounds.empty()) {
            CHECK_EQ(in.sounds[0].label, std::string("stray"));
            CHECK(in.sounds[0].files.size() == 1 && in.sounds[0].files[0].fileId == 4242u);
        }
    }
    // 64-bit pointers that land 8 bytes before address 0: the target wraps to the top of
    // the address space, and `target + count * stride` wraps back below the file's size.
    {
        Pf p("AMSP", "AMSP", 33);
        const size_t root = p.b.size();
        p.zeros(84);   // ScriptFileDataV33 with 8-byte pointers
        auto u32at = [&p](size_t at, uint32_t v) { for (int k = 0; k < 4; ++k) p.b[at + size_t(k)] = uint8_t(v >> (8 * k)); };
        u32at(root + 16, 2);                                        // handler[2]
        p.set_rel(root + 16, -int64_t(root + 16 + 4) - 8);
        u32at(root + 28, 2);                                        // metaSound[2]
        p.set_rel(root + 28, -int64_t(root + 28 + 4) - 8);
        const ex::SoundScriptView v = ex::read_sound_script(p.finish(), scriptTemplate());
        CHECK(v.ok);
        CHECK_EQ(v.pointerSize, 8);
        CHECK(v.sounds.empty());
        CHECK(v.handlers.empty());
    }
}

CM_TEST(audio_view, many_sounds_naming_one_shared_list_are_paid_for) {
    // 3,000 sounds all name one list of 3,000 files, and 3,000 handlers one code array
    // of 3,000 bytes: 9 million files and 9 MB of code from a file of ~0.4 MB.
    constexpr uint32_t kN = 3000;
    Payload p;
    const size_t root = p.alloc(60);
    const size_t sounds = p.alloc(78 * size_t(kN));
    const size_t files = p.alloc(28 * size_t(kN));
    for (uint32_t k = 0; k < kN; ++k) p.file(files + 28 * size_t(k) + 24, 100 + k);
    for (uint32_t i = 0; i < kN; ++i) {
        p.u64(sounds + 78 * size_t(i) + 8, tok("death"));
        p.arr(sounds + 78 * size_t(i) + 16, kN, files);
    }
    p.arr(root + 20, kN, sounds);
    std::vector<uint8_t> code;
    for (uint32_t k = 0; k < kN / 10; ++k) {
        code.push_back(0x04);
        code.push_back(0x02);
        const uint64_t t = tok("death");
        for (int b = 0; b < 8; ++b) code.push_back(uint8_t(t >> (8 * b)));
    }
    const size_t handlers = p.alloc(20 * size_t(kN));
    const size_t at = p.bytes(code);
    for (uint32_t i = 0; i < kN; ++i) p.arr(handlers + 20 * size_t(i) + 12, uint32_t(code.size()), at);
    p.arr(root + 12, kN, handlers);
    const std::vector<uint8_t> file = make_packfile("AMSP", {{"AMSP", 33, p.b}});

    const auto t0 = std::chrono::steady_clock::now();
    const ex::SoundScriptView v = ex::read_sound_script(file, scriptTemplate());
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    CHECK(v.ok);
    CHECK(v.truncated);
    CHECK_EQ(v.sounds.size(), size_t(kN));
    CHECK_EQ(v.handlers.size(), size_t(kN));
    // What was copied stays within the budget: four times the chunk and 64 KiB.
    uint64_t copied = uint64_t(v.fileCount) * 28;
    for (const ex::ScriptHandler& h : v.handlers) copied += h.code.size();
    CHECK(copied <= 4ull * file.size() + 65536);
    CHECK(copied > 0);
    // A handler that names one sound 300 times lists it once.
    for (const ex::ScriptHandler& h : v.handlers)
        if (!h.code.empty()) {
            CHECK(h.sounds.size() == 1 && h.sounds[0] == 0);
            break;
        }
    CHECK(seconds < 5.0);
}

namespace {

/// ABIX: @p languages slots that all name one shared list of @p entries banks; entry 0
/// names file 6100, the rest none.
std::vector<uint8_t> shared_bank_index(uint32_t languages, uint32_t entries) {
    Pf p("ABIX", "BIDX", 0);
    const size_t langs = p.array_ptr(languages);
    p.point(langs, p.b.size());
    std::vector<size_t> lists;
    for (uint32_t i = 0; i < languages; ++i) lists.push_back(p.array_ptr(entries));
    if (!entries) return p.finish();
    const size_t list = p.b.size();
    p.zeros(8 * size_t(entries));
    for (size_t l : lists) p.point(l, list);
    const int64_t rel = int64_t(p.b.size()) - int64_t(list);
    for (int k = 0; k < 8; ++k) p.b[list + size_t(k)] = uint8_t(uint64_t(rel) >> (8 * k));
    p.u16(uint16_t(0x100 + (6100 - 1) % 0xFF00));
    p.u16(uint16_t(0x100 + (6100 - 1) / 0xFF00));
    return p.finish();
}

} // namespace

CM_TEST(audio_view, bank_lists_shared_by_every_language_are_counted_together) {
    {
        const std::vector<uint8_t> f = shared_bank_index(8, 4);
        const ex::BankIndexView v = ex::read_bank_index(f.data(), f.size());
        CHECK(v.ok);
        CHECK(v.note.empty());
        CHECK_EQ(v.languages.size(), size_t(8));
        for (const ex::BankIndexLanguage& l : v.languages) CHECK(l.banks.size() == 4 && l.banks[0] == 6100u && l.filled == 1);
        CHECK(v.used == std::vector<uint32_t>{0});
    }
    // Six slots on one list of 200,000: five fit the 2^20 entries, the sixth does not.
    {
        const std::vector<uint8_t> f = shared_bank_index(6, 200000);
        const ex::BankIndexView v = ex::read_bank_index(f.data(), f.size());
        CHECK(v.ok);
        CHECK_EQ(v.languages.size(), size_t(6));
        if (v.languages.size() == 6) {
            for (size_t i = 0; i < 5; ++i) CHECK_EQ(v.languages[i].banks.size(), size_t(200000));
            CHECK(v.languages[5].banks.empty());
            CHECK(v.languages[5].error.find("past what the viewer reads") != std::string::npos);
        }
        CHECK_FALSE(v.note.empty());
        CHECK_EQ(v.bankSlots, 200000u);
    }
    // More language slots than the viewer reads.
    {
        const std::vector<uint8_t> f = shared_bank_index(40, 0);
        const ex::BankIndexView v = ex::read_bank_index(f.data(), f.size());
        CHECK(v.ok);
        CHECK_EQ(v.languages.size(), size_t(ex::kBankIndexMaxLanguages));
        CHECK(v.note.find("40 language slots") != std::string::npos);
    }
}
