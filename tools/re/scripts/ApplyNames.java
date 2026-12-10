// Names functions from a list "<hex address>\t<Class>::<name>[\t...]" without touching functions that already carry
// a name (the native tables' labels): creates the function where none exists and puts it in the class's namespace
// (nested "A::B::name" namespaces are created as needed). Names the program refuses are reported and skipped.
// Argument: the list file.
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Function;
import ghidra.program.model.symbol.Namespace;
import ghidra.program.model.symbol.SourceType;
import java.nio.file.Files;
import java.nio.file.Paths;

public class ApplyNames extends GhidraScript {
	@Override
	public void run() throws Exception {
		int done = 0, kept = 0, bad = 0;
		for (String line : Files.readAllLines(Paths.get(getScriptArgs()[0]))) {
			String[] f = line.split("\t");
			if (f.length < 2 || f[1].isEmpty()) {
				continue;
			}
			Address a = toAddr(Long.parseLong(f[0], 16));
			Function fn = getFunctionAt(a);
			if (fn == null) {
				disassemble(a);
				fn = createFunction(a, null);
			}
			if (fn == null) {
				continue;
			}
			if (fn.getSymbol().getSource() != SourceType.DEFAULT) {
				kept++;
				continue;
			}
			try {
				String name = f[1];
				Namespace ns = currentProgram.getGlobalNamespace();
				int depth = 0;
				int sep;
				// split on "::" outside template brackets
				java.util.List<String> parts = new java.util.ArrayList<>();
				int start = 0;
				for (int i = 0; i < name.length() - 1; i++) {
					char c = name.charAt(i);
					if (c == '<') {
						depth++;
					}
					else if (c == '>') {
						depth--;
					}
					else if (depth == 0 && c == ':' && name.charAt(i + 1) == ':' && !name.substring(start, i).startsWith("operator")) {
						parts.add(name.substring(start, i));
						start = i + 2;
						i++;
					}
				}
				String leaf = name.substring(start);
				for (String p : parts) {
					Namespace n = currentProgram.getSymbolTable().getNamespace(p, ns);
					if (n == null) {
						n = currentProgram.getSymbolTable().createClass(ns, p, SourceType.USER_DEFINED);
					}
					ns = n;
				}
				fn.setName(leaf, SourceType.USER_DEFINED);
				fn.setParentNamespace(ns);
				done++;
			}
			catch (Exception e) {
				if (bad++ < 20) {
					println("cannot name " + f[0] + " " + f[1] + ": " + e.getMessage());
				}
			}
		}
		println("named " + done + ", kept " + kept + ", refused " + bad);
	}
}
