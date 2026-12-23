// Export, for every function entry listed in an XbSymbolDatabase table, how many bytes the original
// code pops on return (Ghidra's stack purge, derived from its RET instructions).
// Usage (headless): -postScript ExportStackPurge.java <symbols.txt> <out.txt>
// Output lines: "<hex address> <purge bytes|?> <name>"
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Function;
import ghidra.program.model.listing.Instruction;
import ghidra.program.model.listing.InstructionIterator;
import java.io.*;
import java.util.regex.*;

public class ExportStackPurge extends GhidraScript {
    @Override
    public void run() throws Exception {
        String[] args = getScriptArgs();
        Pattern p = Pattern.compile("__FUN__\\w+?__(\\w+)\\(.*= 0x([0-9a-fA-F]+)");
        try (BufferedReader in = new BufferedReader(new FileReader(args[0]));
             PrintWriter out = new PrintWriter(new FileWriter(args[1]))) {
            String line;
            while ((line = in.readLine()) != null) {
                Matcher m = p.matcher(line);
                if (!m.find()) continue;
                Address a = toAddr(Long.parseLong(m.group(2), 16));
                Function f = getFunctionAt(a);
                if (f == null) f = createFunction(a, null);
                String purge = "?";
                if (f != null) {
                    // Prefer the operand of the RET instructions inside the body; all must agree.
                    int seen = -1; boolean conflict = false;
                    InstructionIterator it = currentProgram.getListing().getInstructions(f.getBody(), true);
                    while (it.hasNext()) {
                        Instruction ins = it.next();
                        if (!ins.getMnemonicString().equalsIgnoreCase("RET")) continue;
                        int n = ins.getNumOperands() > 0 && ins.getScalar(0) != null ? (int) ins.getScalar(0).getValue() : 0;
                        if (seen >= 0 && seen != n) conflict = true;
                        seen = n;
                    }
                    if (seen >= 0 && !conflict) purge = Integer.toString(seen);
                    else if (!f.isStackPurgeSizeValid()) purge = "?";
                    else if (!conflict) purge = Integer.toString(f.getStackPurgeSize());
                }
                out.printf("%08x %s %s%n", a.getOffset(), purge, m.group(1));
            }
        }
    }
}
