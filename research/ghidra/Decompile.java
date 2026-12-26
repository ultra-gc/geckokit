// Writes the decompiled C of the functions at the given addresses (hex) or names to the first argument's file. An
// address outside any function gets a new one, disassembled from there. Arguments: <out.c> <address or name>...
import ghidra.app.decompiler.*;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Function;
import java.io.*;

public class Decompile extends GhidraScript {
    @Override
    public void run() throws Exception {
        String[] args = getScriptArgs();
        DecompInterface decomp = new DecompInterface();
        decomp.openProgram(currentProgram);
        try (PrintWriter out = new PrintWriter(new FileWriter(args[0]))) {
            for (int i = 1; i < args.length; i++) {
                Function f;
                if (args[i].matches("(0x)?[0-9A-Fa-f]{8}")) {
                    Address a = toAddr(Long.parseUnsignedLong(args[i].replace("0x", ""), 16));
                    f = getFunctionContaining(a);
                    if (f == null) {
                        disassemble(a);
                        f = createFunction(a, null);
                    }
                } else {
                    f = getGlobalFunctions(args[i]).stream().findFirst().orElse(null);
                }
                if (f == null) {
                    out.println("// nothing at " + args[i]);
                    continue;
                }
                DecompileResults r = decomp.decompileFunction(f, 120, monitor);
                out.println("// " + f.getName() + " @ " + f.getEntryPoint());
                out.println(r.decompileCompleted() ? r.getDecompiledFunction().getC()
                                                   : "// failed: " + r.getErrorMessage());
            }
        }
    }
}
