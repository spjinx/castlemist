// Castlemist > Avatar > Import Humanoid from Manifest (selected avatar .fbx). The work is
// GW2AvatarImport's, in the base package; the menu item stays here because Start Here tells
// from it whether the Avatar package is installed.

using UnityEditor;

namespace Castlemist.Avatar
{
    static class GW2AvatarImportMenu
    {
        [MenuItem("Castlemist/Avatar/Import Humanoid from Manifest (selected avatar .fbx)")]
        static void Menu() => GW2AvatarImport.ApplyToSelection();
    }
}
