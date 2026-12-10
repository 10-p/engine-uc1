// Names functions from a list "<hex address>\t<Class>::<name>" (tools/re/xbe_natives.py's output): creates the
// function where none exists and puts it in the class's namespace. Argument: the list file.
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Function;
import ghidra.program.model.symbol.Namespace;
import ghidra.program.model.symbol.SourceType;
import java.nio.file.Files;
import java.nio.file.Paths;

public class ApplyLabels extends GhidraScript {
	@Override
	public void run() throws Exception {
		int done = 0;
		for (String line : Files.readAllLines(Paths.get(getScriptArgs()[0]))) {
			String[] f = line.split("\t");
			if (f.length < 2) {
				continue;
			}
			Address a = toAddr(Long.parseLong(f[0], 16));
			Function fn = getFunctionAt(a);
			if (fn == null) {
				disassemble(a);
				fn = createFunction(a, null);
			}
			if (fn == null) {
				println("no function at " + f[0]);
				continue;
			}
			String name = f[1];
			Namespace ns = currentProgram.getGlobalNamespace();
			int sep = name.lastIndexOf("::");
			if (sep > 0) {
				ns = getNamespace(null, name.substring(0, sep));
				if (ns == null) {
					ns = currentProgram.getSymbolTable().createClass(currentProgram.getGlobalNamespace(), name.substring(0, sep), SourceType.USER_DEFINED);
				}
				name = name.substring(sep + 2);
			}
			fn.setName(name, SourceType.USER_DEFINED);
			fn.setParentNamespace(ns);
			done++;
		}
		println("labelled " + done);
	}
}
