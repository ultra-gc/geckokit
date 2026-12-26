// Lists the instructions between two addresses whose text contains one of the words.
// Arguments: <out.txt> <from> <to> <word>...
import ghidra.app.script.GhidraScript;
import ghidra.program.model.listing.*;
import java.io.*;

public class FindText extends GhidraScript {
    @Override
    public void run() throws Exception {
        String[] args = getScriptArgs();
        try (PrintWriter out = new PrintWriter(new FileWriter(args[0]))) {
            InstructionIterator it = currentProgram.getListing().getInstructions(
                currentProgram.getAddressFactory().getAddressSet(toAddr(args[1]), toAddr(args[2])), true);
            while (it.hasNext()) {
                Instruction i = it.next();
                String s = i.toString().toLowerCase();
                for (int w = 3; w < args.length; w++) {
                    if (s.contains(args[w].toLowerCase())) {
                        Function f = getFunctionContaining(i.getAddress());
                        out.println(i.getAddress() + "  " + i + "  ; "
                                    + (f == null ? "?" : f.getName() + " @ " + f.getEntryPoint()));
                        break;
                    }
                }
            }
        }
    }
}
