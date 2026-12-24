#:package SharpHDiffPatch.Core@2.3.0
// Fresh installs get their named game types when the SPT launcher first runs.
// Reproduce the launcher's delta in the ignored build directory only.
using SharpHDiffPatch.Core;

var game = Path.GetFullPath(args[0]);
const string relative = @"EscapeFromTarkov_Data\Managed\Assembly-CSharp.dll";
var patch = new HDiffPatch();
patch.Initialize(Path.Combine(game, @"SPT_Runtime\SPT_Data\Launcher\Patches\SPT-core", relative + ".delta"));
var output = Path.Combine(Directory.CreateDirectory("artifacts/refs").FullName, "Assembly-CSharp.dll");
patch.Patch(Path.Combine(game, relative), output + ".tmp", true);
File.Move(output + ".tmp", output, true);
