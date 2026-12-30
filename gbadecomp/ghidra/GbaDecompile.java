// Legt die gefundenen Funktionen an und schreibt ihr Pseudo-C. Argumente: Liste (Adresse je Zeile, ungerade = Thumb), Codebereiche, Ziel, Register
import ghidra.app.cmd.disassemble.ArmDisassembleCommand;
import ghidra.app.decompiler.*;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.*;
import ghidra.program.model.listing.*;
import ghidra.program.model.symbol.SourceType;
import java.io.*;
import java.nio.file.*;
import java.util.*;

public class GbaDecompile extends GhidraScript {
    @Override public void run() throws Exception {
        String[] args = getScriptArgs();
        List<String> all = Files.readAllLines(Path.of(args[0]));
        Set<String> want = new HashSet<>(Files.readAllLines(Path.of(args[1])));
        currentProgram.getMemory().getBlock(toAddr(0x08000000)).setWrite(false);         // dann setzt Ghidra Konstanten ein
        int[][] ram = {{0x02000000, 0x40000}, {0x03000000, 0x8000}, {0x04000000, 0x400}, {0x05000000, 0x400}, {0x06000000, 0x18000}, {0x07000000, 0x400}};
        String[] names = {"EWRAM", "IWRAM", "IO", "PAL", "VRAM", "OAM"};
        for (int i = 0; i < ram.length; i++) {
            var b = currentProgram.getMemory().createUninitializedBlock(names[i], toAddr(ram[i][0]), ram[i][1], false);
            b.setWrite(true);
            if (i == 2) b.setVolatile(true);
        }
        for (String row : Files.readAllLines(Path.of(args[3]))) {
            String[] p = row.split(" ");
            createLabel(toAddr(Long.parseLong(p[0], 16)), p[1], true);
        }
        for (String s : all) {
            long v = Long.parseLong(s, 16);
            Address a = toAddr(v & ~1L);
            new ArmDisassembleCommand(a, null, (v & 1) == 1).applyTo(currentProgram, monitor);
            if (getFunctionAt(a) == null) createFunction(a, String.format("sub_%08x", v & ~1L));
        }
        for (Instruction i : currentProgram.getListing().getInstructions(true)) {      // pop {r1}; bx r1 ist ein Ruecksprung
            Instruction p = i.getPrevious();
            if (i.getMnemonicString().equals("bx") && p != null && p.getMnemonicString().equals("pop") && p.toString().contains(i.getDefaultOperandRepresentation(0)))
                i.setFlowOverride(FlowOverride.RETURN);
        }
        DecompInterface d = new DecompInterface();
        d.openProgram(currentProgram);
        int n = 0;
        try (PrintWriter out = new PrintWriter(args[2], "UTF-8")) {
            out.println("/* Pseudo-C aus Ghidra, zum Lesen gedacht und nicht direkt kompilierbar. */");
            for (String s : all) {
                if (!want.contains(s)) continue;
                Function f = getFunctionAt(toAddr(Long.parseLong(s, 16) & ~1L));
                if (f == null) continue;
                DecompileResults r = d.decompileFunction(f, 30, monitor);
                if (r.getDecompiledFunction() == null) { out.println("\n/* " + f.getName() + ": " + r.getErrorMessage().trim() + " */"); continue; }
                out.println("\n/* " + f.getEntryPoint() + " */" + r.getDecompiledFunction().getC());
                n++;
            }
        }
        println("GBADECOMP " + n + " Funktionen");
    }
}
