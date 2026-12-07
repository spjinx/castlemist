// castlemist: the questions Refresh Open World Scene In Place and Terrain Holes (in place) put before they delete or
// overwrite anything (2026-12-05, R15). The menus read their decision provider and batch-mode test from here, so the
// EditMode tests can drive both menus with an injected answer and with batch mode on or off; production code never
// sets them. Reset() puts the dialogs back.
using System;
using UnityEditor;
using UnityEngine;

namespace Castlemist
{
    public static class RefreshDialogs
    {
        public const string RefreshTitle = "Refresh Open World Scene In Place";
        public const string HolesTitle = "Terrain Holes (in place)";

        /// The refresh menu's question (the dialog below unless a test replaced it).
        public static Func<RefreshPlan, RefreshChoice> RefreshProvider = AskRefresh;
        /// Terrain Holes (in place)'s question.
        public static Func<RefreshPlan, RefreshChoice> HolesProvider = AskHoles;
        /// Whether no dialog can be answered (batch mode): then neither menu asks, and both keep.
        public static Func<bool> BatchMode = () => Application.isBatchMode;

        public static void Reset()
        {
            RefreshProvider = AskRefresh;
            HolesProvider = AskHoles;
            BatchMode = () => Application.isBatchMode;
        }

        /// Apply everything (0), Cancel (1; also Esc and closing the window) or Refresh but keep cells and holes (2).
        public static RefreshChoice AskRefresh(RefreshPlan plan)
        {
            int r = EditorUtility.DisplayDialogComplex(RefreshTitle, RefreshMessage(plan), "Apply everything", "Cancel", "Refresh but keep cells and holes");
            return RefreshPlan.FromDialogButton(r);
        }

        public static string RefreshMessage(RefreshPlan plan)
        {
            return "Nothing has changed yet. This refresh would delete, overwrite or replace:\n\n" + plan.Summary();
        }

        public static RefreshChoice AskHoles(RefreshPlan plan)
        {
            return EditorUtility.DisplayDialog(HolesTitle, HolesMessage(plan), "Overwrite holes", "Cancel")
                ? RefreshChoice.ApplyAll : RefreshChoice.Cancel;
        }

        public static string HolesMessage(RefreshPlan plan)
        {
            return "Nothing has changed yet. Terrain Holes (in place) would:\n\n" + plan.Summary();
        }
    }
}
