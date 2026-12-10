// Creates the functions Ghidra's analysis left out of an executable block: code that is reached only through tables
// built at run time (UC1's static initializers at the end of .text build some native tables with immediates), or
// through vtables the analysis did not follow. A function start is taken where a 16-byte aligned address follows
// padding (0x90/0xCC), a ret, or the end of a known instruction, holds no pointer into the block (jump tables) and
// disassembles; and where disassembled code outside any function starts on such an address or is referenced (vtable
// slots). Then the auto-analysis runs over the new code.
// Arguments: block names (default ".text"), and/or hex addresses ("0x0020a0a0") to make functions at first.
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Data;
import ghidra.program.model.listing.Function;
import ghidra.program.model.listing.Instruction;
import ghidra.program.model.listing.Listing;
import ghidra.program.model.mem.Memory;
import ghidra.program.model.mem.MemoryBlock;
import java.util.ArrayList;
import java.util.List;

public class FillGaps extends GhidraScript {
	private boolean padding(byte b) {
		return b == (byte) 0x90 || b == (byte) 0xCC;
	}

	@Override
	public void run() throws Exception {
		Listing listing = currentProgram.getListing();
		Memory mem = currentProgram.getMemory();
		List<MemoryBlock> blocks = new ArrayList<>();
		int made = 0;
		for (String a : getScriptArgs()) {
			if (a.startsWith("0x")) {
				Address ad = toAddr(Long.parseLong(a.substring(2), 16));
				if (getFunctionAt(ad) == null) {
					disassemble(ad);
					if (createFunction(ad, null) != null) {
						made++;
					}
				}
			}
			else if (mem.getBlock(a) != null) {
				blocks.add(mem.getBlock(a));
			}
		}
		if (blocks.isEmpty() && getScriptArgs().length == 0) {
			blocks.add(mem.getBlock(".text"));
		}
		for (int pass = 0; pass < 3; pass++) {
			int before = made;
			for (MemoryBlock blk : blocks) {
				long lo = blk.getStart().getOffset(), hi = blk.getEnd().getOffset();
				Address a = blk.getStart();
				while (a.compareTo(blk.getEnd()) < 0) {
					if (monitor.isCancelled()) {
						return;
					}
					Instruction ins = listing.getInstructionContaining(a);
					if (ins != null) {
						// code the analysis disassembled (reached through a table) but made no function of
						if (ins.getAddress().equals(a) && getFunctionContaining(a) == null
								&& ((a.getOffset() & 15) == 0 || getReferencesTo(a).length > 0)) {
							Function f = createFunction(a, null);
							if (f != null) {
								made++;
								a = f.getBody().getMaxAddress().next();
								continue;
							}
						}
						a = ins.getMaxAddress().next();
						continue;
					}
					Data dd = listing.getDefinedDataContaining(a);
					if (dd != null && dd.isDefined()) {
						a = dd.getMaxAddress().next();
						continue;
					}
					if ((a.getOffset() & 15) == 0 && !padding(getByte(a)) && getByte(a) != 0) {
						byte prev = getByte(a.subtract(1));
						boolean after = padding(prev) || prev == (byte) 0xC3 || listing.getInstructionContaining(a.subtract(1)) != null;
						long word = mem.getInt(a) & 0xffffffffL;
						if (after && !(word >= lo && word <= hi)) {
							if (disassemble(a)) {
								Function f = createFunction(a, null);
								if (f != null) {
									made++;
									a = f.getBody().getMaxAddress().next();
									continue;
								}
							}
						}
					}
					a = a.add(1);
				}
			}
			println("pass " + pass + ": " + (made - before) + " functions");
			if (made == before) {
				break;
			}
		}
		analyzeChanges(currentProgram);
		println("made " + made + " functions");
	}
}
