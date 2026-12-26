// Writes the instructions from one address to another. Arguments: <out.s> <from> <to>
import ghidra.app.script.GhidraScript;
import ghidra.program.model.listing.*;
import java.io.*;

public class ListAt extends GhidraScript {
    @Override
    public void run() throws Exception {
        String[] args = getScriptArgs();
        try (PrintWriter out = new PrintWriter(new FileWriter(args[0]))) {
            InstructionIterator it = currentProgram.getListing().getInstructions(
                currentProgram.getAddressFactory().getAddressSet(toAddr(args[1]), toAddr(args[2])), true);
            while (it.hasNext()) {
                Instruction i = it.next();
                String ref = "";
                for (var r : i.getReferencesFrom()) {
                    Function f = getFunctionAt(r.getToAddress());
                    if (f != null) ref = "  ; " + f.getName();
                }
                out.println(i.getAddress() + "  " + i + ref);
            }
        }
    }
}
