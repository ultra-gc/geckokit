// Names functions from the files given as arguments: lines of "address name", or "name = .text:0x80003100; // type:
// function" as in a decompilation's config/<id>/symbols.txt and a game's game.ld. An address inside a function gets a
// label; one outside any function gets a new function there.
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Function;
import ghidra.program.model.symbol.SourceType;
import java.nio.file.*;
import java.util.regex.*;

public class ApplyNames extends GhidraScript {
    static final Pattern PLAIN = Pattern.compile("([0-9A-Fa-f]{8})\\s+(\\S+).*");
    static final Pattern ASSIGNED = Pattern.compile("(\\S+)\\s*=\\s*(?:\\.\\w+:)?0x([0-9A-Fa-f]{8});(.*)");

    @Override
    public void run() throws Exception {
        for (String path : getScriptArgs()) {
            int named = 0;
            for (String line : Files.readAllLines(Paths.get(path))) {
                line = line.trim();
                String name, at;
                Matcher m;
                if ((m = PLAIN.matcher(line)).matches()) {
                    at = m.group(1);
                    name = m.group(2);
                } else if ((m = ASSIGNED.matcher(line)).matches()) {
                    if (m.group(3).contains("type:") && !m.group(3).contains("type:function")) {
                        continue;
                    }
                    name = m.group(1);
                    at = m.group(2);
                } else {
                    continue;
                }
                if (name.startsWith("?")) {
                    continue;                   // an unknown name in the symbols
                }
                Address a = toAddr(Long.parseUnsignedLong(at, 16));
                if (currentProgram.getMemory().getBlock(a) == null) {
                    continue;
                }
                name = name.replaceAll("[^A-Za-z0-9_:<>~,.@$]", "_");
                try {
                    Function f = getFunctionAt(a);
                    if (f == null && getFunctionContaining(a) != null) {
                        createLabel(a, name, true, SourceType.USER_DEFINED);
                    } else {
                        if (f == null) {
                            disassemble(a);
                            f = createFunction(a, name);
                        }
                        f.setName(name, SourceType.USER_DEFINED);
                    }
                    named++;
                } catch (Exception e) {
                    // a name that's there already, or no code at the address
                }
            }
            println(path + ": " + named + " named");
        }
    }
}
