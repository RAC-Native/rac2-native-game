// Applies a names table (address,name,kind,scope,source; `#` comments) to the current program: functions get created
// and renamed, data addresses get a primary label. Only rows whose scope is in <scopes> (comma-separated, e.g.
// core,mp) are applied; rows outside loaded memory are skipped. With <gp hex>, also labels `_gp` (so the MIPS
// analyzers resolve $gp). Headless: -preScript ApplyNames.java <table.csv> <scopes> [<gp hex>]
//@category rac2-native

import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Function;
import ghidra.program.model.symbol.SourceType;
import ghidra.program.model.symbol.Symbol;
import java.nio.file.Files;
import java.nio.file.Path;

public class ApplyNames extends GhidraScript {
    @Override
    protected void run() throws Exception {
        String[] args = getScriptArgs();
        if (args.length < 2) { printerr("usage: ApplyNames.java <table.csv> <scopes> [<gp hex>]"); return; }
        java.util.Set<String> scopes = java.util.Set.of(args[1].split(","));
        int functions = 0, labels = 0, skipped = 0, otherScope = 0;
        for (String line : Files.readAllLines(Path.of(args[0]))) {
            if (line.isBlank() || line.startsWith("#")) continue;
            String[] f = line.split(",");
            if (!scopes.contains(f[3])) { otherScope++; continue; }
            Address a = toAddr(Long.decode(f[0]));
            if (!currentProgram.getMemory().contains(a)) { skipped++; continue; }
            if (f[2].equals("function")) {
                disassemble(a);
                Function fn = getFunctionAt(a);
                if (fn == null) fn = createFunction(a, f[1]);
                if (fn != null) { fn.setName(f[1], SourceType.IMPORTED); functions++; } else { printerr("cannot create function " + f[1] + " at " + a); }
            } else {
                Symbol s = createLabel(a, f[1], true, SourceType.IMPORTED);
                if (s != null) labels++;
            }
        }
        if (args.length >= 3) {
            createLabel(toAddr(Long.decode(args[2])), "_gp", true, SourceType.IMPORTED);
        }
        println(String.format("ApplyNames %s: %d functions, %d labels, %d outside loaded memory, %d for other scopes", args[0], functions, labels, skipped, otherScope));
    }
}
