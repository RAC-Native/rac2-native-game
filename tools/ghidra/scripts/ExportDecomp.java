// Writes the decompiled C of every function to <out dir>/<block>.c (game code: the folder must be under work/,
// never committed) and a summary to <out dir>/functions.tsv (address, size, name, named-or-auto).
// Headless: -postScript ExportDecomp.java <out dir>
//@category rac2-native

import ghidra.app.decompiler.DecompInterface;
import ghidra.app.decompiler.DecompileResults;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.listing.Function;
import ghidra.program.model.mem.MemoryBlock;
import ghidra.program.model.symbol.SourceType;
import java.io.PrintWriter;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.HashMap;
import java.util.Map;

public class ExportDecomp extends GhidraScript {
    @Override
    protected void run() throws Exception {
        Path out = Path.of(getScriptArgs()[0]);
        Files.createDirectories(out);
        DecompInterface dec = new DecompInterface();
        dec.openProgram(currentProgram);
        Map<String, PrintWriter> files = new HashMap<>();
        int n = 0, named = 0, failed = 0;
        try (PrintWriter tsv = new PrintWriter(Files.newBufferedWriter(out.resolve("functions.tsv")))) {
            tsv.println("address\tsize\tname\tsource");
            for (Function f : currentProgram.getFunctionManager().getFunctions(true)) {
                if (monitor.isCancelled()) break;
                MemoryBlock b = currentProgram.getMemory().getBlock(f.getEntryPoint());
                String block = b == null ? "unknown" : b.getName().replace(".", "");
                PrintWriter w = files.computeIfAbsent(block, k -> {
                    try { return new PrintWriter(Files.newBufferedWriter(out.resolve(k + ".c"))); } catch (Exception e) { throw new RuntimeException(e); }
                });
                boolean isNamed = f.getSymbol().getSource() != SourceType.DEFAULT;
                tsv.printf("%s\t%d\t%s\t%s%n", f.getEntryPoint(), f.getBody().getNumAddresses(), f.getName(), isNamed ? "named" : "auto");
                DecompileResults r = dec.decompileFunction(f, 60, monitor);
                if (r.decompileCompleted()) {
                    w.println("// " + f.getEntryPoint() + " " + f.getName());
                    w.println(r.getDecompiledFunction().getC());
                } else {
                    w.println("// " + f.getEntryPoint() + " " + f.getName() + ": decompilation failed: " + r.getErrorMessage());
                    failed++;
                }
                n++;
                if (isNamed) named++;
            }
        }
        for (PrintWriter w : files.values()) w.close();
        println(String.format("ExportDecomp: %d functions (%d named), %d failed, into %s", n, named, failed, out));
    }
}
