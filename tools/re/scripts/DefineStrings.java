// Defines the UTF-16 and ASCII texts of the program's data blocks that the analysis left undefined, so that the
// decompiler shows them as literals (UC1's XBE holds most of its TCHAR texts as plain bytes). A UTF-16 text is
// at least 2 printable characters, 2-byte aligned and NUL-terminated; an ASCII text at least 4 characters.
// Arguments: block names (default ".rdata" ".data").
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.data.TerminatedStringDataType;
import ghidra.program.model.data.TerminatedUnicodeDataType;
import ghidra.program.model.listing.Data;
import ghidra.program.model.listing.Listing;
import ghidra.program.model.mem.Memory;
import ghidra.program.model.mem.MemoryBlock;
import java.util.ArrayList;
import java.util.List;

public class DefineStrings extends GhidraScript {
	private static boolean printable(int c) {
		return c >= 0x20 && c < 0x7f || c == 9 || c == 10 || c == 13;
	}

	// True when [a, end] holds no instruction and no text, after clearing the other data the analysis put there
	// (UTF-16 character pairs such as 0x00450053 read as pointers into .data).
	private boolean clearable(Listing listing, Address a, Address end) throws Exception {
		Data first = listing.getDefinedDataContaining(a);
		if (first != null && (first.hasStringValue() || !first.getAddress().equals(a) && first.getDataType().getLength() > 4)) {
			return false;
		}
		ghidra.program.model.listing.DataIterator it = listing.getDefinedData(new ghidra.program.model.address.AddressSet(a, end), true);
		boolean any = first != null;
		while (it.hasNext()) {
			Data d = it.next();
			if (d.hasStringValue() || d.getLength() > 4 && !d.getDataType().getName().startsWith("undefined")) {
				return false;
			}
			any = true;
		}
		if (listing.getInstructions(new ghidra.program.model.address.AddressSet(a, end), true).hasNext()) {
			return false;
		}
		if (any) {
			clearListing(first != null ? first.getAddress() : a, end);
		}
		return true;
	}

	@Override
	public void run() throws Exception {
		Memory mem = currentProgram.getMemory();
		Listing listing = currentProgram.getListing();
		List<MemoryBlock> blocks = new ArrayList<>();
		for (String a : getScriptArgs()) {
			if (mem.getBlock(a) != null) {
				blocks.add(mem.getBlock(a));
			}
		}
		if (blocks.isEmpty()) {
			blocks.add(mem.getBlock(".rdata"));
			blocks.add(mem.getBlock(".data"));
		}
		int wide = 0, narrow = 0, failed = 0;
		for (MemoryBlock blk : blocks) {
			if (!blk.isInitialized()) {
				continue;
			}
			long start = blk.getStart().getOffset();
			int size = (int) blk.getSize();
			byte[] b = new byte[size];
			blk.getBytes(blk.getStart(), b);
			int i = 0;
			while (i < size - 4) {
				// UTF-16 run
				if ((i & 1) == 0 && printable(b[i] & 0xff) && b[i + 1] == 0) {
					int j = i;
					while (j + 1 < size && printable(b[j] & 0xff) && b[j + 1] == 0) {
						j += 2;
					}
					int n = (j - i) / 2;
					if (n >= 2 && j + 1 < size && b[j] == 0 && b[j + 1] == 0) {
						Address a = toAddr(start + i);
						if (clearable(listing, a, a.add(j + 1 - i))) {
							try {
								createData(a, TerminatedUnicodeDataType.dataType);
								wide++;
							}
							catch (Exception e) {
								if (failed++ < 5) {
									println("cannot define " + a + ": " + e.getMessage());
								}
							}
						}
						i = j + 2;
						continue;
					}
				}
				// ASCII run
				if (printable(b[i] & 0xff)) {
					int j = i;
					while (j < size && printable(b[j] & 0xff)) {
						j++;
					}
					if (j - i >= 4 && j < size && b[j] == 0) {
						Address a = toAddr(start + i);
						if (clearable(listing, a, a.add(j - i))) {
							try {
								createData(a, TerminatedStringDataType.dataType);
								narrow++;
							}
							catch (Exception e) {
							}
						}
						i = j + 1;
						continue;
					}
				}
				i++;
			}
		}
		println("defined " + wide + " UTF-16 and " + narrow + " ASCII texts");
	}
}
