// Lists the virtual function tables Ghidra found through RTTI whose class name matches a pattern, slot by slot,
// with what identifies each function: its name if it has one, else the engine's own function-name texts it refers
// to (every guarded function carries its name as a text for the error history; the text sits in the function's
// catch block, which Ghidra lists as a function of its own right behind it).
// Arguments: one regular expression for the class name, e.g. "FD3DRenderInterface"; or, for a binary without
// RTTI, "str:<name text>" (e.g. "str:FD3DRenderInterface::SetMaterial"): the table that holds that function.
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Data;
import ghidra.program.model.listing.Function;
import ghidra.program.model.listing.FunctionIterator;
import ghidra.program.model.mem.Memory;
import ghidra.program.model.symbol.Reference;
import ghidra.program.model.symbol.Symbol;
import ghidra.program.model.symbol.SymbolIterator;
import java.util.ArrayList;
import java.util.List;
import java.util.regex.Pattern;

public class VtableNames extends GhidraScript {
	private List<String> texts(Function f) {
		List<String> out = new ArrayList<>();
		for (Address a : f.getBody().getAddresses(true)) {
			for (Reference r : getReferencesFrom(a)) {
				Data d = getDataAt(r.getToAddress());
				if (d != null && d.hasStringValue()) {
					String s = String.valueOf(d.getValue());
					if (s.length() > 2 && s.length() < 120 && !out.contains(s)) {
						out.add(s);
					}
				}
			}
		}
		return out;
	}

	@Override
	public void run() throws Exception {
		Pattern want = Pattern.compile(getScriptArgs()[0].startsWith("str:") ? "^$" : getScriptArgs()[0]);
		Memory mem = currentProgram.getMemory();
		SymbolIterator it = currentProgram.getSymbolTable().getAllSymbols(true);
		System.out.println("//==== vtables");
		while (it.hasNext()) {
			Symbol s = it.next();
			if (!s.getName().equals("vftable")) {
				continue;
			}
			String cls = s.getParentNamespace().getName(true);
			if (!want.matcher(cls).find()) {
				continue;
			}
			System.out.println(cls + " @ " + s.getAddress());
			Address a = s.getAddress();
			for (int slot = 0; slot < 400; slot++) {
				Address at = a.add(4L * slot);
				if (slot > 0 && getSymbolAt(at) != null && !getSymbolAt(at).isDynamic()) {
					break;      // the next table or other named data
				}
				long v = mem.getInt(at) & 0xffffffffL;
				Address target = currentProgram.getAddressFactory().getDefaultAddressSpace().getAddress(v);
				Function f = getFunctionAt(target);
				if (f == null) {
					break;
				}
				List<String> t = texts(f);
				// The catch blocks right behind the function, up to the next ordinary function.
				FunctionIterator after = currentProgram.getFunctionManager().getFunctions(f.getBody().getMaxAddress().add(1), true);
				int n = 0;
				while (after.hasNext() && n < 4) {
					Function g = after.next();
					if (!g.getName().startsWith("Catch")) {
						break;
					}
					for (String x : texts(g)) {
						if (!t.contains(x)) {
							t.add(x);
						}
					}
					n++;
				}
				System.out.println(String.format("%3d %s %s (%d bytes) %s", slot, target, f.getName(true), f.getBody().getNumAddresses(), t));
			}
		}
		// "str:<text>": the table that holds the function carrying this name text (for binaries without RTTI).
		if (getScriptArgs()[0].startsWith("str:")) {
			String text = getScriptArgs()[0].substring(4);
			ghidra.program.model.listing.DataIterator di = currentProgram.getListing().getDefinedData(true);
			Function owner = null;
			while (di.hasNext() && owner == null) {
				Data d = di.next();
				if (d.hasStringValue() && String.valueOf(d.getValue()).equals(text)) {
					for (Reference r : getReferencesTo(d.getAddress())) {
						Function f = getFunctionContaining(r.getFromAddress());
						while (f != null && f.getName().startsWith("Catch")) {
							f = getFunctionBefore(f);        // the function the catch block belongs to
						}
						if (f != null) {
							owner = f;
						}
					}
				}
			}
			if (owner == null) {
				System.out.println("// no function carries \"" + text + "\"");
			}
			else {
				for (Reference r : getReferencesTo(owner.getEntryPoint())) {
					if (!r.getReferenceType().isData()) {
						continue;
					}
					Address a = r.getFromAddress();
					// Back to the table's first slot: as long as the word before is a function's address too.
					while (true) {
						Address prev = a.subtract(4);
						long v = mem.getInt(prev) & 0xffffffffL;
						Function pf = getFunctionAt(currentProgram.getAddressFactory().getDefaultAddressSpace().getAddress(v));
						if (pf == null || getReferencesTo(a).length > 0 && a != r.getFromAddress()) {
							break;
						}
						a = prev;
					}
					System.out.println("table holding " + owner.getName(true) + " @ " + a);
					for (int slot = 0; slot < 400; slot++) {
						Address at = a.add(4L * slot);
						long v = mem.getInt(at) & 0xffffffffL;
						Address target = currentProgram.getAddressFactory().getDefaultAddressSpace().getAddress(v);
						Function f = getFunctionAt(target);
						if (f == null) {
							// Code Ghidra made no function of (nothing but the table points at it): its address only.
							ghidra.program.model.mem.MemoryBlock b = mem.getBlock(target);
							if (b == null || !b.isExecute()) {
								break;
							}
							System.out.println(String.format("%3d %s (no function defined here)", slot, target));
							continue;
						}
						List<String> t = texts(f);
						FunctionIterator after = currentProgram.getFunctionManager().getFunctions(f.getBody().getMaxAddress().add(1), true);
						int n = 0;
						while (after.hasNext() && n < 4) {
							Function g = after.next();
							if (!g.getName().startsWith("Catch")) {
								break;
							}
							for (String x : texts(g)) {
								if (!t.contains(x)) {
									t.add(x);
								}
							}
							n++;
						}
						System.out.println(String.format("%3d %s %s (%d bytes) %s", slot, target, f.getName(true), f.getBody().getNumAddresses(), t));
					}
				}
			}
		}
		System.out.println("//==== end");
	}
}
