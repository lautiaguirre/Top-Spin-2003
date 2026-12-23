// Decompila funciones y lista referencias. Uso (headless -postScript/-process):
//   Decomp.java <out.txt> <item> [<item> ...]
// item: 0xADDR (decompila la funcion que contiene ADDR; si no hay, la crea en ADDR)
//       x:0xADDR (lista referencias a ADDR y la funcion que contiene cada una)
//       s:texto  (busca el string ASCII exacto y lista referencias)
//       c:0xADDR (lista llamadores de la funcion en ADDR)
import ghidra.app.script.GhidraScript;
import ghidra.app.decompiler.*;
import ghidra.program.model.address.*;
import ghidra.program.model.listing.*;
import ghidra.program.model.symbol.*;
import ghidra.program.model.mem.*;
import ghidra.app.cmd.function.CreateFunctionCmd;
import java.io.*;

public class Decomp extends GhidraScript {
    PrintWriter out;
    DecompInterface di;

    Address A(String s) { return currentProgram.getAddressFactory().getDefaultAddressSpace().getAddress(Long.decode(s)); }

    String fn(Address a) {
        Function f = getFunctionContaining(a);
        return f == null ? "(sin funcion)" : f.getName() + "@" + f.getEntryPoint();
    }

    void refs(Address a) {
        out.println("== refs a " + a);
        for (Reference r : getReferencesTo(a)) out.println("  " + r.getFromAddress() + " " + r.getReferenceType() + " en " + fn(r.getFromAddress()));
    }

    void decomp(Address a) throws Exception {
        Function f = getFunctionContaining(a);
        if (f == null) {
            new CreateFunctionCmd(a).applyTo(currentProgram);
            f = getFunctionAt(a);
        }
        if (f == null) { out.println("== " + a + ": no se pudo crear funcion"); return; }
        DecompileResults r = di.decompileFunction(f, 120, monitor);
        out.println("== " + f.getName() + " @ " + f.getEntryPoint() + " (pedido " + a + ")");
        out.println(r.decompileCompleted() ? r.getDecompiledFunction().getC() : "fallo: " + r.getErrorMessage());
    }

    @Override
    public void run() throws Exception {
        String[] args = getScriptArgs();
        out = new PrintWriter(new FileWriter(args[0]));
        di = new DecompInterface();
        di.openProgram(currentProgram);
        for (int i = 1; i < args.length; i++) {
            String it = args[i];
            try {
                if (it.startsWith("x:")) refs(A(it.substring(2)));
                else if (it.startsWith("c:")) {
                    Function f = getFunctionAt(A(it.substring(2)));
                    out.println("== llamadores de " + it.substring(2));
                    if (f != null) for (Function c : f.getCallingFunctions(monitor)) out.println("  " + c.getName() + "@" + c.getEntryPoint());
                    refs(A(it.substring(2)));
                } else if (it.startsWith("s:")) {
                    byte[] b = (it.substring(2) + "\0").getBytes("US-ASCII");
                    Memory m = currentProgram.getMemory();
                    Address p = m.getMinAddress();
                    while ((p = m.findBytes(p, b, null, true, monitor)) != null) { refs(p); p = p.add(1); }
                } else decomp(A(it));
            } catch (Exception e) { out.println("== " + it + ": error " + e); }
            out.flush();
        }
        out.close();
    }
}
