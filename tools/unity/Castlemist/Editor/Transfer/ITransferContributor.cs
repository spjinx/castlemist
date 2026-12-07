// castlemist: one piece of a map transfer into the terrain project (exhaustive-importer WP06, 2026-11-19).
// MapTransfer finds every class implementing ITransferContributor (TypeCache), so a later area adds its own file
// under Editor/Transfer/ and nothing else: water and holes (WP09), lights (WP10), lighting (WP11), occlusion (WP12),
// destructibles and particles (WP14), interactables (WP15), audio (WP16), scene look (WP17), foliage (WP18).
//
// A contributor:
//   - claims what it carries (cell children by name, objects under the map / environment roots by name prefix), so
//     the inventory can say what nobody carries;
//   - builds its part on the work copy: per cell (BuildCell, on the cell's clone in the work scene) and once for the
//     whole map (Build, under ctx.Systems);
//   - lists the scene bindings the placement snippet applies in the target (things a prefab cannot hold:
//     RenderSettings, the camera, the descriptor, permissions, the target's own sea or sun).
using System.Collections.Generic;
using UnityEngine;

namespace Castlemist
{
    public enum TransferRule
    {
        Carry,            // copied as it is (after the keep test)
        CarryRebind,      // copied, and the placement snippet re-points it at something in the target scene
        CarryNeedsBake,   // copied, but baked data must be rebuilt in the target (light volumes, probes, occlusion)
        Drop,             // deliberately not carried (with a reason)
        NotApplicable,    // the target has its own (terrain, sea, sky)
    }

    public sealed class TransferItem
    {
        public string Category, Path, Reason, Owner;
        public int Count;
        public TransferRule Rule;

        public TransferItem(string category, string path, int count, TransferRule rule, string reason, string owner = null)
        {
            Category = category; Path = path; Count = count; Rule = rule; Reason = reason; Owner = owner;
        }
    }

    /// One thing the placement snippet does in the target scene. Kind is free text the template knows
    /// (e.g. "layer", "renderSettings", "permissions"); Target names the object, Value carries the data.
    public sealed class TransferBinding
    {
        public string Kind, Target, Value, Owner;
        public TransferBinding(string kind, string target, string value, string owner) { Kind = kind; Target = target; Value = value; Owner = owner; }
    }

    public interface ITransferContributor
    {
        /// Short id used in the report ("props", "water", ...).
        string Name { get; }

        /// Lower runs first.
        int Order { get; }

        /// Cell children (exact names) this contributor carries; MapTransfer removes the cell children nobody claims.
        IEnumerable<string> CellChildren { get; }

        /// Items found in the source scene with the rule this contributor applies to them.
        IEnumerable<TransferItem> Inventory(TransferContext ctx);

        /// Called once per cell on the work copy, before the cell prefab is saved. @p src is the source scene's cell
        /// (read it, never change it); @p clone is the copy in the work scene.
        void BuildCell(TransferContext ctx, Transform src, Transform clone);

        /// Called once after every cell, with ctx.Systems ready for map-wide content.
        void Build(TransferContext ctx);

        /// The scene bindings for the placement snippet (scene_bindings.json).
        IEnumerable<TransferBinding> Bindings(TransferContext ctx);
    }
}
