// Lists the places that refer to each address, with their functions. Arguments: <out.txt> <addr>...
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Function;
import ghidra.program.model.symbol.Reference;
import java.io.*;

public class RefsTo extends GhidraScript {
    @Override
    public void run() throws Exception {
        String[] args = getScriptArgs();
        try (PrintWriter out = new PrintWriter(new FileWriter(args[0]))) {
            for (int i = 1; i < args.length; i++) {
                Address a = toAddr(Long.parseUnsignedLong(args[i].replace("0x", ""), 16));
                out.println("// " + args[i]);
                for (Reference r : getReferencesTo(a)) {
                    Function f = getFunctionContaining(r.getFromAddress());
                    out.println(r.getFromAddress() + " " + (f == null ? "?" : f.getName() + " @ " + f.getEntryPoint()));
                }
            }
        }
    }
}
