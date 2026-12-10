// Dumps, for every function of the program, what a matcher needs to pair it with the same source function in
// another build (UC1's XBE against UT2003's retail DLLs): one line per function,
//   <entry hex>\t<name>\t<bytes>\t<instructions>\t<calls>\t<texts>\t<consts>\t<mnemonics>\t<catch texts>
// calls: the targets of its direct and import calls in order ("0x<entry>" or "ext:<name>"), "|"-separated;
// texts: the strings it refers to; consts: its non-address immediates and member displacements;
// mnemonics: its instruction mnemonics in address order (space-separated);
// catch texts: the strings of the catch blocks right behind it (the guard's function name in UT2003's DLLs).
// Argument: the output file.
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.lang.Register;
import ghidra.program.model.listing.Data;
import ghidra.program.model.listing.Function;
import ghidra.program.model.listing.FunctionIterator;
import ghidra.program.model.listing.Instruction;
import ghidra.program.model.listing.InstructionIterator;
import ghidra.program.model.mem.Memory;
import ghidra.program.model.mem.MemoryBlock;
import ghidra.program.model.scalar.Scalar;
import ghidra.program.model.symbol.Reference;
import ghidra.program.model.symbol.Symbol;
import java.io.PrintWriter;
import java.util.ArrayList;
import java.util.List;

public class MatchFeatures extends GhidraScript {
	private Memory mem;

	private String clean(String s) {
		return s.replace("\\", "\\\\").replace("\t", "\\t").replace("\n", "\\n").replace("\r", "\\r").replace("|", "\\p");
	}

	// The text at an address: a defined string, or NUL-terminated ASCII / UTF-16 read directly.
	private String textAt(Address a) {
		Data d = getDataAt(a);
		if (d != null && d.hasStringValue()) {
			return String.valueOf(d.getValue());
		}
		try {
			MemoryBlock b = mem.getBlock(a);
			if (b == null || b.isExecute()) {
				return null;
			}
			byte[] buf = new byte[256];
			int n = mem.getBytes(a, buf);
			// UTF-16
			StringBuilder w = new StringBuilder();
			for (int i = 0; i + 1 < n; i += 2) {
				int c = (buf[i] & 0xff) | ((buf[i + 1] & 0xff) << 8);
				if (c == 0) {
					break;
				}
				if (c < 0x20 || c > 0x7e) {
					w.setLength(0);
					break;
				}
				w.append((char) c);
			}
			if (w.length() >= 3) {
				return w.toString();
			}
			StringBuilder s = new StringBuilder();
			for (int i = 0; i < n; i++) {
				int c = buf[i] & 0xff;
				if (c == 0) {
					break;
				}
				if (c < 0x20 && c != 9 && c != 10 || c > 0x7e) {
					return null;
				}
				s.append((char) c);
			}
			return s.length() >= 4 ? s.toString() : null;
		}
		catch (Exception e) {
			return null;
		}
	}

	private List<String> texts(Function f) {
		List<String> out = new ArrayList<>();
		InstructionIterator it = currentProgram.getListing().getInstructions(f.getBody(), true);
		while (it.hasNext()) {
			Instruction ins = it.next();
			for (Reference r : ins.getReferencesFrom()) {
				if (!r.getReferenceType().isData()) {
					continue;
				}
				String s = textAt(r.getToAddress());
				if (s != null && !out.contains(s)) {
					out.add(s);
				}
			}
			for (int i = 0; i < ins.getNumOperands(); i++) {
				for (Object o : ins.getOpObjects(i)) {
					if (o instanceof Scalar) {
						long v = ((Scalar) o).getUnsignedValue();
						if (v > 0x10000) {
							try {
								Address a = toAddr(v);
								if (mem.contains(a)) {
									String s = textAt(a);
									if (s != null && !out.contains(s)) {
										out.add(s);
									}
								}
							}
							catch (Exception e) {
							}
						}
					}
				}
			}
		}
		return out;
	}

	@Override
	public void run() throws Exception {
		mem = currentProgram.getMemory();
		PrintWriter out = new PrintWriter(getScriptArgs()[0]);
		FunctionIterator fi = currentProgram.getFunctionManager().getFunctions(true);
		while (fi.hasNext()) {
			Function f = fi.next();
			if (monitor.isCancelled()) {
				break;
			}
			StringBuilder calls = new StringBuilder(), consts = new StringBuilder(), mn = new StringBuilder();
			int count = 0;
			InstructionIterator it = currentProgram.getListing().getInstructions(f.getBody(), true);
			while (it.hasNext()) {
				Instruction ins = it.next();
				count++;
				if (mn.length() > 0) {
					mn.append(' ');
				}
				mn.append(ins.getMnemonicString().toLowerCase());
				if (ins.getFlowType().isCall()) {
					for (Reference r : ins.getReferencesFrom()) {
						Address t = r.getToAddress();
						String key = null;
						if (t.isExternalAddress()) {
							Symbol s = getSymbolAt(t);
							key = "ext:" + (s != null ? s.getName(true) : t.toString());
						}
						else {
							Function g = getFunctionAt(t);
							if (g != null && g.isThunk() && g.getThunkedFunction(true) != null && g.getThunkedFunction(true).isExternal()) {
								key = "ext:" + g.getThunkedFunction(true).getName(true);
							}
							else if (g != null) {
								key = "0x" + Long.toHexString(t.getOffset());
							}
							else {
								// call through an import table slot: the slot's symbol
								Symbol s = getSymbolAt(t);
								if (s != null && r.getReferenceType().isIndirect()) {
									Reference[] rr = getReferencesFrom(t);
									if (rr.length > 0 && rr[0].getToAddress().isExternalAddress()) {
										Symbol es = getSymbolAt(rr[0].getToAddress());
										key = "ext:" + (es != null ? es.getName(true) : s.getName(true));
									}
								}
								if (key == null && mem.contains(t) && mem.getBlock(t).isExecute()) {
									key = "0x" + Long.toHexString(t.getOffset());
								}
							}
						}
						if (key != null) {
							if (calls.length() > 0) {
								calls.append('|');
							}
							calls.append(clean(key));
						}
					}
				}
				for (int i = 0; i < ins.getNumOperands(); i++) {
					Object[] objs = ins.getOpObjects(i);
					boolean stack = false;
					for (Object o : objs) {
						if (o instanceof Register) {
							String rn = ((Register) o).getName();
							if (rn.equals("ESP") || rn.equals("EBP")) {
								stack = true;
							}
						}
					}
					if (stack) {
						continue;
					}
					for (Object o : objs) {
						if (o instanceof Scalar) {
							long v = ((Scalar) o).getUnsignedValue();
							if (v >= 0x10000 && mem.contains(toAddr(v))) {
								continue;
							}
							if (v > 1 && v != 0xffffffffL) {
								if (consts.length() > 0) {
									consts.append(' ');
								}
								consts.append(Long.toHexString(v));
							}
						}
					}
				}
			}
			// catch blocks behind the function
			List<String> ct = new ArrayList<>();
			FunctionIterator after = currentProgram.getFunctionManager().getFunctions(f.getBody().getMaxAddress().add(1), true);
			int n = 0;
			while (after.hasNext() && n < 6) {
				Function g = after.next();
				if (!g.getName().startsWith("Catch")) {
					break;
				}
				for (String x : texts(g)) {
					if (!ct.contains(x)) {
						ct.add(x);
					}
				}
				n++;
			}
			StringBuilder ts = new StringBuilder();
			for (String s : texts(f)) {
				if (ts.length() > 0) {
					ts.append('|');
				}
				ts.append(clean(s));
			}
			StringBuilder cts = new StringBuilder();
			for (String s : ct) {
				if (cts.length() > 0) {
					cts.append('|');
				}
				cts.append(clean(s));
			}
			out.println("0x" + Long.toHexString(f.getEntryPoint().getOffset()) + "\t" + clean(f.getName(true)) + "\t"
					+ f.getBody().getNumAddresses() + "\t" + count + "\t" + calls + "\t" + ts + "\t" + consts + "\t" + mn + "\t" + cts);
		}
		out.close();
		println("features written");
	}
}
