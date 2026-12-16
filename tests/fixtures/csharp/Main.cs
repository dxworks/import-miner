global using System.Linq;
using System;
using static System.Math;
using Json = Newtonsoft.Json.JsonConvert;
using Map = System.Collections.Generic.Dictionary<string, int>;
using Pair = (int a, string b);
using global::Acme.Tools;
#if NET8_0
using Acme.OnlyNet8;
#endif
// using Not.An.Import;

namespace Acme
{
    using Acme.Inner;
    class C { void F() { using var f = Open(); using (var g = Open()) { } } string s = @"
using Not.An.Import;
"; }
}
