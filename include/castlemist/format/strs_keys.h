#ifndef STRS_KEYS_H
#define STRS_KEYS_H

// Optional RC4 decryption layer for "strs" string tables.
//
// GW2's packed strs records are RC4-encrypted with an 8-byte per-textId
// "password" the client receives at runtime (see gw2-strs-decrypt notes). This
// module loads two capture/derived tables so the browser can decrypt them:
//   * keys     : textId,key8_hex     (from a live-client capture -> textkeys.csv)
//   * textbase : fileId,baseTextId   (from TextPackManifest -> strs_textbase.csv)
// The record's global textId = baseTextId(for this file's fileId) + recordIndex.
// Without both tables the packed records stay flagged (same as before).
//
// Thread safety: the tables are published as immutable snapshots. A load (UI thread)
// swaps in a new snapshot; each lookup below reads one snapshot for its whole call, so
// preview workers may call them while the keys are reloaded. A caller that needs several
// lookups to agree (a textId's file, its base and its decoded text) takes one Snapshot
// and passes it to each (review R46b M6): separate calls may each see a different load.

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "castlemist/format/strs_view.h"   // castlemist::strs::Record

namespace castlemist::skeys {

/// @brief Both tables as one load left them (immutable; see the thread-safety note).
struct Tables;
using Snapshot = std::shared_ptr<const Tables>;

/// The tables as they are now. Never null.
Snapshot snapshot();

/// Where a textId's string is: the strs file and that file's baseTextId, from one snapshot.
struct TextLocation {
    uint32_t file_id = 0;   ///< 0: unknown (no textbase, or no file whose span holds the textId)
    long long base = -1;    ///< the file's baseTextId; the record is textId - base
};
TextLocation locate_textid(const Snapshot& tables, long long textId);

/// decode_record_text (below) with the keys of @p tables.
std::wstring decode_record_text(const Snapshot& tables, const uint8_t* data, size_t size, long long baseTextId,
                                uint32_t index);

bool textbase_ready(const Snapshot& tables);

/// @brief Load "textId,key8_hex" rows from @p keys_path and "fileId,baseTextId" rows from
/// @p textbase_path, and publish both in one snapshot, so no lookup sees one without the
/// other (review R46b M6). A file that cannot be opened leaves its table as it was.
struct PairLoad {
    long keys = -1;       ///< keys after the load (as load_keys), -1 when the file did not open
    long textbase = -1;   ///< rows read (as load_textbase), -1 when the file did not open
};
PairLoad load_keys_and_textbase(const std::wstring& keys_path, const std::wstring& textbase_path);

/// Same framing as castlemist::strs::records(), but packed records are also RC4-decrypted
/// when a key for their textId is loaded (textId = baseTextId + index; pass
/// baseTextId < 0 when unknown, which leaves every packed record locked).
std::vector<castlemist::strs::Record> records(const uint8_t* data, size_t size, long long baseTextId);

/// Load "textId,key8_hex" rows (lines starting with '#' or "textId" ignored).
/// Merges into the existing table. Returns number of keys after load, -1 on open error.
long load_keys(const std::wstring& path);

/// A record of a strs blob under a key that came with a pasted chat link.
enum class PastedKey {
    Opened,       ///< the key opens it: it is among the keys of this run now
    WasOpen,      ///< plain text, or a key that opens it is loaded: nothing changed
    DoesNotOpen,  ///< it gives no text: nothing changed
    NoText,       ///< the blob has no such record
    Blank,        ///< the record is empty
};
/// Tries @p key on the record @p index of @p data (textId = baseTextId + index). It is kept in
/// memory for this run only, for this text only, and only when what it gives reads as a text.
/// A loaded key that opens the record always stays.
PastedKey try_pasted_key(const uint8_t* data, size_t size, long long baseTextId, uint32_t index, uint64_t key);

/// Load "fileId,baseTextId" rows. Returns rows loaded, -1 on open error.
long load_textbase(const std::wstring& path);

bool   keys_ready();
size_t key_count();
bool   textbase_ready();

/// baseTextId for whichever of these fileIds appears in the textbase map, or -1.
long long base_for_fileids(const std::vector<uint32_t>& file_ids);

/// Full strs listing, decrypting packed records when a key is known.
///   baseTextId < 0  -> packed records are flagged (can't resolve textId).
/// Mirrors castlemist::strs::decode's output format so it can drop into the same surface.
std::wstring decode(const uint8_t* data, size_t size, long long baseTextId);

/// --- textId -> string resolution (uses the txtm-derived textbase map) --------
/// fileId of the strs file that holds `textId` = the entry whose baseTextId is the
/// greatest one <= textId (and within one file's span). 0 if unknown / no textbase.
uint32_t fileid_for_textid(long long textId);

/// Text of a single strs record (the `index`-th) in a decoded strs blob -- raw
/// UTF-16 verbatim, or RC4-decrypted when the key for its textId (baseTextId+index)
/// is loaded. Empty if `index` is out of range or the record is packed with no key.
std::wstring decode_record_text(const uint8_t* data, size_t size, long long baseTextId, uint32_t index);

} // namespace castlemist::skeys

#endif // STRS_KEYS_H
