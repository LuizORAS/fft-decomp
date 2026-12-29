package main

import (
	"fmt"
	"os"
	"path/filepath"
	"strings"
	"testing"
)

func TestPortMemoryForms(t *testing.T) {
	disassembly := strings.Join([]string{
		"CMakeFiles/fft.dir/work/src/battle/a.c.o:     file format elf32-i386",
		"00000000 <battle_a>:",
		"   0:\t8b 4e 1c                                        \tmov    0x1c(%esi),%ecx",
		"   3:\t8b 4f 08                                        \tmov    0x8(%edi),%ecx",
		"   6:\t89 04 99                                        \tmov    %eax,(%ecx,%ebx,4)",
		"   9:\tc6 43 de 80                                     \tmovb   $0x80,-0x22(%ebx)",
		"   d:\t8b 44 24 04                                     \tmov    0x4(%esp),%eax",
		"  11:\t8b 80 00 00 00 00                               \tmov    0x0(%eax),%eax",
		"\t\t\t13: R_386_32\tg_battle_table",
		"  17:\t8d 04 40                                        \tlea    (%eax,%eax,2),%eax",
		"  1a:\tff 50 08                                        \tcall   *0x8(%eax)",
		"  1d:\tf3 a5                                           \trep movsl %ds:(%esi),%es:(%edi)",
		"  1f:\t66 0f 1f 44 00 00                               \tnopw   0x0(%eax,%eax,1)",
		"  25:\t0f b7 04 40                                     \tmovzwl (%eax,%eax,2),%eax",
		"  29:\t8b 81 00 00 00 00                               \tmov    0x0(%ecx),%eax",
		"\t\t\t2b: dir32\t_g_world_table",
		"  2f:\ta1 00 00 00 00                                  \tmov    0x0,%eax",
		"  34:\t8b 14 85 10 00 00 00                            \tmov    0x10(,%eax,4),%edx",
		"\t\t\t37: R_386_32\tg_battle_table",
	}, "\n")
	forms, err := portMemoryForms([]byte(disassembly))
	if err != nil {
		t.Fatal(err)
	}
	want := []portMemoryForm{
		{bytes: []byte{0x8b, 0x4e, 0x1c}, base: 6, index: -1, scale: 1, disp: 0x1c, text: "mov 0x1c(%esi),%ecx"},
		{bytes: []byte{0x89, 0x04, 0x99}, base: 1, index: 3, scale: 4, text: "mov %eax,(%ecx,%ebx,4)"},
		{bytes: []byte{0xc6, 0x43, 0xde, 0x80}, base: 3, index: -1, scale: 1, disp: -0x22, text: "movb $0x80,-0x22(%ebx)"},
		{bytes: []byte{0x0f, 0xb7, 0x04, 0x40}, base: 0, index: 0, scale: 2, text: "movzwl (%eax,%eax,2),%eax"},
		{bytes: []byte{0x8b, 0x14, 0x85, 0x10, 0x00, 0x00, 0x00}, base: -1, index: 0, scale: 4, disp: 0x10, text: "mov 0x10(,%eax,4),%edx"},
	}
	if len(forms) != len(want) {
		t.Fatalf("got %d forms: %+v", len(forms), forms)
	}
	for index, form := range forms {
		expected := want[index]
		if string(form.bytes) != string(expected.bytes) || form.base != expected.base || form.index != expected.index ||
			form.scale != expected.scale || form.disp != expected.disp || form.text != expected.text {
			t.Errorf("form %d: got %+v, want %+v", index, form, expected)
		}
	}
	header := string(portMemoryFormsHeader("linux32", forms[:1]))
	if !strings.Contains(header, `{3, {0x8b, 0x4e, 0x1c}, 6, -1, 1, 28, "mov 0x1c(%esi),%ecx"},`) {
		t.Fatalf("header:\n%s", header)
	}
}

// x86-64's: an address through a register's low half takes a prefix, one
// through r8 to r15 a bit of another, and each is a form of its own.
func TestPortMemoryFormsWide(t *testing.T) {
	disassembly := strings.Join([]string{
		"CMakeFiles/fft.dir/work/src/battle/a.c.o:     file format elf64-x86-64",
		"0000000000000000 <battle_a>:",
		"   0:\t8b 4e 1c                                        \tmov    0x1c(%rsi),%ecx",
		"   3:\t67 8b 4e 1c                                     \tmov    0x1c(%esi),%ecx",
		"   7:\t41 8b 4c 24 1c                                  \tmov    0x1c(%r12),%ecx",
		"   c:\t67 45 8b 4c 24 1c                               \tmov    0x1c(%r12d),%r9d",
		"  12:\t8b 48 08                                        \tmov    0x8(%rax),%ecx",
		"  15:\t8b 05 00 00 00 00                               \tmov    0x0(%rip),%eax        # 1b <battle_a+0x1b>",
		"\t\t\t17: R_X86_64_PC32\tg_battle_table-0x4",
		"  1b:\t8b 44 24 04                                     \tmov    0x4(%rsp),%eax",
		"  1f:\t66 2e 0f 1f 84 00 00 00 00 00                   \tcs nopw 0x0(%rax,%rax,1)",
		"  29:\tf3 a5                                           \trep movsl %ds:(%rsi),%es:(%rdi)",
	}, "\n")
	forms, err := portMemoryForms([]byte(disassembly))
	if err != nil {
		t.Fatal(err)
	}
	var got []string
	for _, form := range forms {
		got = append(got, fmt.Sprintf("%s: %d", form.text, form.base))
	}
	want := "mov 0x1c(%rsi),%ecx: 6; mov 0x1c(%esi),%ecx: 6; mov 0x1c(%r12),%ecx: 12; mov 0x1c(%r12d),%r9d: 12"
	if strings.Join(got, "; ") != want {
		t.Fatalf("got %s, want %s", strings.Join(got, "; "), want)
	}
	if _, err := portMemoryForms([]byte("   0:\t8b 4e 1c \tmov    0x1c(%zmm1),%ecx")); err == nil {
		t.Fatal("an address through no general register")
	}
	divisions := portCPUDivisions([]byte("0000000000000000 <battle_a>:\n   0:\t48 f7 f9 \tidiv   %rcx\n   3:\t48 f7 7e 08 \tidivq  0x8(%rsi)"))
	if strings.Join(divisions, "; ") != "battle_a: idiv %rcx; battle_a: idivq 0x8(%rsi)" {
		t.Fatalf("divisions: %q", divisions)
	}
}

func TestSkipPortPlatform(t *testing.T) {
	root := t.TempDir()
	for _, file := range []string{"src/battle/battle_a.c", "src/port/memory.c", "src/port/test/memory_test.c"} {
		path := filepath.Join(root, filepath.FromSlash(file))
		if err := os.MkdirAll(filepath.Dir(path), 0o755); err != nil {
			t.Fatal(err)
		}
		if err := os.WriteFile(path, []byte("int x;\n"), 0o644); err != nil {
			t.Fatal(err)
		}
	}
	if err := validateSourceInventory(root, "src", map[string]bool{"src/battle/battle_a.c": true}, "test"); err != nil {
		t.Fatalf("src/port read as the game's: %v", err)
	}
	if err := os.WriteFile(filepath.Join(root, "src", "battle", "orphan.c"), nil, 0o644); err != nil {
		t.Fatal(err)
	}
	if err := validateSourceInventory(root, "src", map[string]bool{"src/battle/battle_a.c": true}, "test"); err == nil {
		t.Fatal("an orphan outside src/port passed")
	}
}

func TestPortCPUDivisions(t *testing.T) {
	disassembly := strings.Join([]string{
		"00000000 <battle_a>:",
		"   0:\t51                                              \tpush   %ecx",
		"   1:\te8 fc ff ff ff                                  \tcall   2 <battle_a+0x2>",
		"\t\t\t2: R_386_PC32\tport_divide_signed",
		"00000010 <battle_b>:",
		"  10:\tf7 f9                                           \tidiv   %ecx",
		"  12:\tf7 74 24 08                                     \tdivl   0x8(%esp)",
		"  16:\td8 f1                                           \tfdiv   %st(1),%st",
	}, "\n")
	want := []string{"battle_b: idiv   %ecx", "battle_b: divl   0x8(%esp)"}
	got := portCPUDivisions([]byte(disassembly))
	for index := range got {
		got[index] = strings.Join(strings.Fields(got[index]), " ")
	}
	for index := range want {
		want[index] = strings.Join(strings.Fields(want[index]), " ")
	}
	if strings.Join(got, "\n") != strings.Join(want, "\n") {
		t.Errorf("got %q, want %q", got, want)
	}
}
