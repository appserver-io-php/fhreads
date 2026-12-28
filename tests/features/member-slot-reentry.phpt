--TEST--
Storing a value runs user code that uses the same call site with an ordinary object
--FILE--
<?php
/* The conversion of the value lets the call site's cache slot change hands from the
 * Threaded object to a class with ordinary properties and must not write to it
 * afterwards. What would be destroyed is the offset of P::$m. */
class P { public $m = 'plain'; public $n = 'n'; }
class Any extends Threaded { public $m = 0; }
class Text extends Threaded { public string $m = ''; }
class Integer extends Threaded { public int $m = 0; }

function set($o, $v) { $o->m = $v; }
class ToString { function __toString(): string { set(new P, 'inner'); return 'text'; } }
class Serialize { function __serialize(): array { set(new P, 'inner'); return []; } function __unserialize(array $a): void {} }
class Sleep { public $a = 1; function __sleep() { set(new P, 'inner'); return ['a']; } }
set_error_handler(function () { set(new P, 'inner'); return true; });

foreach ([[Text::class, new ToString], [Any::class, new Serialize], [Any::class, new Sleep], [Integer::class, 1.5]] as [$class, $value]) {
    /* the position of the member in the store */
    foreach ([0, 1, 2, 4, 8, 16, 24, 32] as $position) {
        $o = new $class;
        unset($o->m);
        for ($i = 0; $i < $position; $i++) $o["k$i"] = $i;
        $o['m'] = $class === Text::class ? 'x' : 1;
        set($o, $value);
        $p = new P;
        set($p, "p$position");
        if ((array) $p !== ['m' => "p$position", 'n' => 'n']) echo "$class $position: wrong\n";
    }
    echo $class, ' ', is_object($value) ? get_class($value) : $value, " done\n";
}
?>
--EXPECT--
Text ToString done
Any Serialize done
Any Sleep done
Integer 1.5 done
