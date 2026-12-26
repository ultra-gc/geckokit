// Lists the functions between two addresses with their sizes. Arguments: <out.txt> <from> <to>
import ghidra.app.script.GhidraScript;
import ghidra.program.model.listing.*;
import java.io.*;

public class Funcs extends GhidraScript {
    @Override
    public void run() throws Exception {
        String[] args = getScriptArgs();
        try (PrintWriter out = new PrintWriter(new FileWriter(args[0]))) {
            FunctionIterator it = currentProgram.getFunctionManager().getFunctions(toAddr(args[1]), true);
            while (it.hasNext()) {
                Function f = it.next();
                if (f.getEntryPoint().compareTo(toAddr(args[2])) > 0) break;
                out.println(f.getEntryPoint() + " " + Long.toHexString(f.getBody().getNumAddresses()) + " "
                            + f.getName());
            }
        }
    }
}
