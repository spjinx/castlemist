// The flicker of GW2's map lights (docs/research/gw2-map-lighting.md, "The light maths"; the same sums as
// include/castlemist/world/map_light.h). No Unity types: also built by Tests~. GW2LightFlicker plays it.
using System;

namespace Castlemist
{
    public static class GW2LightMath
    {
        public const int Curves = 18, Steps = 32;

        /// Which curve a stored type means: its low 18 bits hold one set bit, the index. 0 (steady) when none is set.
        public static int CurveIndex(int stored)
        {
            int i = 0;
            for (int b = stored & 0x3ffff; b > 1; b >>= 1) ++i;
            return i;
        }

        /// The other kind of flicker: a random walk between waves (fires).
        public static bool Wanders(int stored) { return (stored & 0x40000) != 0; }

        /// The game's curve @p index (0..17) at @p x in 0..1; 1 for any other.
        public static double Curve(int index, double x)
        {
            double e = (((20.139 * x - 40.278) * x + 21.174) * x - 1.0347) * x, f = ((-3.2 * x + 4.8) * x - 0.6) * x;
            double w = 1 - Math.Abs(2 * (x - 0.5));
            switch (index)
            {
                case 1: return x;
                case 2: return e;
                case 3: return e * 0.75 + 0.25;
                case 4: return e * 0.5 + 0.5;
                case 5: return e * 0.25 + 0.75;
                case 6: return (((-4.3561 * x + 16.354) * x - 20.059) * x + 8.0606) * x;
                case 7: return (((-21.333 * x + 42.667) * x - 30.667) * x + 9.3333) * x;
                case 8: return ((5.0667 * x - 11.4) * x + 6.3333) * x;
                case 9: return x * x;
                case 10: return x * x * x * x;
                case 11: return f;
                case 12: return f * 0.75 + 0.25;
                case 13: return f * 0.5 + 0.5;
                case 14: return f * 0.25 + 0.75;
                case 15: return w * w;
                case 16: return w * w * w * w;
                case 17: return w;
                default: return 1;
            }
        }

        /// Every curve at 0, 1 / Steps, .. 1: Curves x (Steps + 1) numbers. An Udon script reads this faster than it sums.
        public static float[] Table()
        {
            var t = new float[Curves * (Steps + 1)];
            for (int c = 0; c < Curves; ++c)
                for (int i = 0; i <= Steps; ++i) t[c * (Steps + 1) + i] = (float)Curve(c, i / (double)Steps);
            return t;
        }
    }
}
