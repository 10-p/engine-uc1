// Decompiles functions of the current program to C and prints them between marker lines.
// Arguments: symbol names (exact, e.g. a mangled export), "re:<regex>" for every function whose name matches,
// "str:<text>" for every function that refers to a text containing <text> (the engine's functions carry their
// names as texts, for its error history), or addresses in hex ("0x10123456"). With "out=<file>" as an argument
// the text goes to that file.
import ghidra.app.decompiler.DecompInterface;
import ghidra.app.decompiler.DecompileResults;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Function;
import ghidra.program.model.symbol.Symbol;
import java.io.PrintWriter;
import java.util.LinkedHashSet;
import java.util.Set;
import java.util.regex.Pattern;

public class Decompile extends GhidraScript {
	@Override
	public void run() throws Exception {
		String[] args = getScriptArgs();
		PrintWriter out = new PrintWriter(System.out, true);
		Set<Function> todo = new LinkedHashSet<>();
		for (String a : args) {
			if (a.startsWith("out=")) {
				out = new PrintWriter(a.substring(4));
			}
			else if (a.startsWith("re:")) {
				Pattern p = Pattern.compile(a.substring(3));
				for (Function f : currentProgram.getFunctionManager().getFunctions(true)) {
					if (p.matcher(f.getName(true)).find()) {
						todo.add(f);
					}
				}
				// Exported names are labels on the function's entry, the function itself may have another name.
				for (Symbol s : currentProgram.getSymbolTable().getAllSymbols(false)) {
					if (p.matcher(s.getName()).find()) {
						Function f = getFunctionAt(s.getAddress());
						if (f != null) {
							todo.add(f);
						}
					}
				}
			}
			else if (a.startsWith("str:")) {
				// Functions that refer to a text containing this (a guard's name, an assertion, a log message).
				String want = a.substring(4);
				ghidra.program.model.listing.DataIterator it = currentProgram.getListing().getDefinedData(true);
				while (it.hasNext()) {
					ghidra.program.model.listing.Data dt = it.next();
					if (!dt.hasStringValue()) {
						continue;
					}
					Object v = dt.getValue();
					if (v == null || !v.toString().contains(want)) {
						continue;
					}
					for (ghidra.program.model.symbol.Reference r : getReferencesTo(dt.getAddress())) {
						Function f = getFunctionContaining(r.getFromAddress());
						if (f != null) {
							todo.add(f);
						}
					}
				}
			}
			else if (a.startsWith("0x")) {
				Address ad = currentProgram.getAddressFactory().getDefaultAddressSpace().getAddress(Long.parseLong(a.substring(2), 16));
				Function f = getFunctionContaining(ad);
				if (f != null) {
					todo.add(f);
				}
				else {
					out.println("// no function at " + a);
				}
			}
			else {
				boolean found = false;
				for (Symbol s : currentProgram.getSymbolTable().getSymbols(a)) {
					Function f = getFunctionAt(s.getAddress());
					if (f != null) {
						todo.add(f);
						found = true;
					}
				}
				if (!found) {
					out.println("// no function named " + a);
				}
			}
		}
		DecompInterface d = new DecompInterface();
		d.openProgram(currentProgram);
		for (Function f : todo) {
			DecompileResults r = d.decompileFunction(f, 120, monitor);
			out.println("//==== " + f.getName(true) + " @ " + f.getEntryPoint() + " (" + f.getBody().getNumAddresses() + " bytes)");
			out.println(r.decompileCompleted() ? r.getDecompiledFunction().getC() : "// decompilation failed: " + r.getErrorMessage());
		}
		out.println("//==== end");
		out.flush();
	}
}
