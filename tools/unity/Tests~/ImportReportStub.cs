// Tests~ only: stand-ins for two Unity-only Editor classes that Unity-free sources compiled here
// reference, so the tests build again (they stopped building when WP03 / WP08 added the references).
//   ImportReport (Application.dataPath, Debug.Log): ImportSummary holds one; no test writes a report.
//   AmatTwins (AssetDatabase): WorldManifest calls Apply on every material entry; here it changes nothing,
//   so no twin is applied in these tests.
namespace Castlemist
{
    public sealed class ImportReport { }

    public static class AmatTwins
    {
        public static void Apply(MaterialsFile.MaterialEntry e) { }
    }
}
