// Lists every virtual function table that carries a symbol (MSVC "vftable" symbols of exported classes), slot by
// slot: "<class>\t<slot>\t<0xtarget>". A table ends at the first word that is not the address of code.
// Argument: the output file.
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.mem.Memory;
import ghidra.program.model.mem.MemoryBlock;
import ghidra.program.model.symbol.Symbol;
import ghidra.program.model.symbol.SymbolIterator;
import java.io.PrintWriter;

public class VtableDump extends GhidraScript {
	@Override
	public void run() throws Exception {
		PrintWriter out = new PrintWriter(getScriptArgs()[0]);
		Memory mem = currentProgram.getMemory();
		SymbolIterator it = currentProgram.getSymbolTable().getAllSymbols(true);
		while (it.hasNext()) {
			Symbol s = it.next();
			if (!s.getName().contains("vftable")) {
				continue;
			}
			String cls = s.getParentNamespace().getName(true);
			Address a = s.getAddress();
			for (int slot = 0; slot < 600; slot++) {
				Address at = a.add(4L * slot);
				if (slot > 0 && getSymbolAt(at) != null && getSymbolAt(at).getName().contains("vftable")) {
					break;
				}
				long v = mem.getInt(at) & 0xffffffffL;
				Address t;
				try {
					t = toAddr(v);
				}
				catch (Exception e) {
					break;
				}
				MemoryBlock b = mem.getBlock(t);
				if (b == null || !b.isExecute()) {
					break;
				}
				out.println(cls + "\t" + slot + "\t0x" + Long.toHexString(v));
			}
		}
		out.close();
	}
}
