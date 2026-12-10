// Writes, for every function of the program that has an exported name, what can be compared between two builds
// of the same source by different compilers: its size, the texts it refers to (its own and its catch blocks':
// function names for the error history, assertions, log messages), and the named functions it calls.
// One line per function: <exported name>\t<size>\t<texts, "|"-separated>\t<calls, "|"-separated>\t<offsets, hex>
// (offsets: the displacements of its memory operands off the stack, i.e. the member offsets and table slots it uses)
// Argument: the output file.
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Data;
import ghidra.program.model.listing.Function;
import ghidra.program.model.listing.FunctionIterator;
import ghidra.program.model.listing.Instruction;
import ghidra.program.model.symbol.Reference;
import ghidra.program.model.symbol.Symbol;
import java.io.PrintWriter;
import java.util.TreeSet;

public class FuncFacts extends GhidraScript {
	// The displacements of the memory operands that are not on the stack ("[esi+0x1c]"): the offsets of the members
	// a function reads and writes, and of the table slots it calls through. They do not depend on the compiler.
	private void offsets(Function f, TreeSet<Integer> offs) {
		ghidra.program.model.listing.InstructionIterator it = currentProgram.getListing().getInstructions(f.getBody(), true);
		while (it.hasNext()) {
			Instruction ins = it.next();
			for (int i = 0; i < ins.getNumOperands(); i++) {
				Object[] objs = ins.getOpObjects(i);
				if (objs.length < 2) {
					continue;
				}
				boolean stack = false, reg = false;
				long disp = -1;
				for (Object o : objs) {
					if (o instanceof ghidra.program.model.lang.Register) {
						String r = ((ghidra.program.model.lang.Register) o).getName();
						reg = true;
						if (r.equals("ESP") || r.equals("EBP")) {
							stack = true;
						}
					}
					else if (o instanceof ghidra.program.model.scalar.Scalar) {
						disp = ((ghidra.program.model.scalar.Scalar) o).getUnsignedValue();
					}
				}
				if (reg && !stack && disp >= 4 && disp < 0x4000) {
					offs.add((int) disp);
				}
			}
		}
	}

	private void collect(Function f, TreeSet<String> texts, TreeSet<String> calls) {
		for (Address a : f.getBody().getAddresses(true)) {
			for (Reference r : getReferencesFrom(a)) {
				Data d = getDataAt(r.getToAddress());
				if (d != null && d.hasStringValue()) {
					String s = String.valueOf(d.getValue()).replace('\t', ' ').replace('\n', ' ').replace('\r', ' ').replace('|', '/');
					if (s.length() > 1 && s.length() < 200) {
						texts.add(s);
					}
				}
				if (r.getReferenceType().isCall() || r.getReferenceType().isIndirect() || r.getReferenceType().isData()) {
					// A call: directly, or through an import table entry.
					Function g = getFunctionAt(r.getToAddress());
					Symbol sym = getSymbolAt(r.getToAddress());
					String n = null;
					if (g != null && !g.getName().startsWith("FUN_") && !g.getName().startsWith("Catch") && r.getReferenceType().isCall()) {
						n = g.getName(true);
					}
					else if (sym != null && sym.isExternalEntryPoint() == false && sym.getParentNamespace() != null
							&& sym.getSource() == ghidra.program.model.symbol.SourceType.IMPORTED && r.getReferenceType().isIndirect()) {
						n = sym.getName(true);
					}
					if (n != null && n.length() < 160) {
						calls.add(n.replace('\t', ' ').replace('|', '/'));
					}
				}
			}
		}
	}

	@Override
	public void run() throws Exception {
		PrintWriter out = new PrintWriter(getScriptArgs()[0]);
		FunctionIterator it = currentProgram.getFunctionManager().getFunctions(true);
		int n = 0;
		while (it.hasNext()) {
			Function f = it.next();
			if (f.getName().startsWith("Catch")) {
				continue;
			}
			// The exported names at the entry (several when the linker folded functions).
			TreeSet<String> names = new TreeSet<>();
			for (Symbol s : currentProgram.getSymbolTable().getSymbols(f.getEntryPoint())) {
				if (s.isExternalEntryPoint() || s.getName().startsWith("?")) {
					names.add(s.getName());
				}
			}
			if (names.isEmpty()) {
				continue;
			}
			TreeSet<String> texts = new TreeSet<>();
			TreeSet<String> calls = new TreeSet<>();
			TreeSet<Integer> offs = new TreeSet<>();
			collect(f, texts, calls);
			offsets(f, offs);
			long size = f.getBody().getNumAddresses();
			FunctionIterator after = currentProgram.getFunctionManager().getFunctions(f.getBody().getMaxAddress().add(1), true);
			int k = 0;
			while (after.hasNext() && k < 6) {
				Function g = after.next();
				if (!g.getName().startsWith("Catch")) {
					break;
				}
				collect(g, texts, calls);
				offsets(g, offs);
				k++;
			}
			for (String name : names) {
				StringBuilder ob = new StringBuilder();
				for (Integer o : offs) {
					ob.append(ob.length() > 0 ? "," : "").append(Integer.toHexString(o));
				}
				out.println(name + "\t" + size + "\t" + String.join("|", texts) + "\t" + String.join("|", calls) + "\t" + ob);
				n++;
			}
		}
		out.close();
		System.out.println("//==== " + n + " functions written");
	}
}
