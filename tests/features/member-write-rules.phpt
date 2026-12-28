--TEST--
One call site writes to members with different rules
--INI--
opcache.enable_cli=1
opcache.jit=tracing
opcache.jit_buffer_size=32M
--FILE--
<?php
class Any extends Threaded { public $m = 0; }
class Integer extends Threaded { public int $m = 0; }
class Text extends Threaded { public ?string $m = null; }
class Once extends Threaded { public readonly mixed $m; }
class Inside extends Threaded { public private(set) mixed $m = 0; }
class Hidden extends Threaded { private $m = 0; }
class Hook extends Threaded { public $m = 0 { set => is_string($value) ? strtoupper($value) : $value * 2; } }
class Magic extends Threaded {
    public $seen;
    public function __set($name, $value) { $this->seen = [$name, $value]; }
}
class Last extends Threaded { public $m; public function __destruct() { $GLOBALS['holder'] = null; } }

function write($o, $value) { return $o->m = $value; }
function attempt($o, $value) {
    try {
        $result = json_encode(write($o, $value));
    } catch (Error $e) {
        $result = get_class($e) . ': ' . $e->getMessage();
    }
    return $result . ' -> ' . json_encode((array) $o);
}
$out = [];
for ($i = 0; $i < 300; $i++) {
    $seen = '';
    foreach ([new Any, new Integer, new Text, new Once, new Inside, new Hidden, new Hook, new Magic] as $o) {
        foreach ([7, 'x', '8', null, 1.5] as $value) {
            $seen .= get_class($o) . ' ' . json_encode($value) . ': ' . @attempt($o, $value) . "\n";
        }
    }
    $out[$seen] = true;
}
echo count($out), "\n", key($out);

/* The old value takes the object that is written to with it. */
$objects = 0;
for ($i = 0; $i < 300; $i++) {
    $holder = new Any;
    $holder->m = new Last;
    write($holder, $i & 1 ? $i : "s$i");
    $objects += $holder === null;
}
var_dump($objects);
?>
--EXPECT--
1
Any 7: 7 -> {"m":7}
Any "x": "x" -> {"m":"x"}
Any "8": "8" -> {"m":"8"}
Any null: null -> {"m":null}
Any 1.5: 1.5 -> {"m":1.5}
Integer 7: 7 -> {"m":7}
Integer "x": TypeError: Cannot assign string to property Integer::$m of type int -> {"m":7}
Integer "8": 8 -> {"m":8}
Integer null: TypeError: Cannot assign null to property Integer::$m of type int -> {"m":8}
Integer 1.5: 1 -> {"m":1}
Text 7: "7" -> {"m":"7"}
Text "x": "x" -> {"m":"x"}
Text "8": "8" -> {"m":"8"}
Text null: null -> {"m":null}
Text 1.5: "1.5" -> {"m":"1.5"}
Once 7: Error: Cannot modify protected(set) readonly property Once::$m from global scope -> []
Once "x": Error: Cannot modify protected(set) readonly property Once::$m from global scope -> []
Once "8": Error: Cannot modify protected(set) readonly property Once::$m from global scope -> []
Once null: Error: Cannot modify protected(set) readonly property Once::$m from global scope -> []
Once 1.5: Error: Cannot modify protected(set) readonly property Once::$m from global scope -> []
Inside 7: Error: Cannot modify private(set) property Inside::$m from global scope -> {"m":0}
Inside "x": Error: Cannot modify private(set) property Inside::$m from global scope -> {"m":0}
Inside "8": Error: Cannot modify private(set) property Inside::$m from global scope -> {"m":0}
Inside null: Error: Cannot modify private(set) property Inside::$m from global scope -> {"m":0}
Inside 1.5: Error: Cannot modify private(set) property Inside::$m from global scope -> {"m":0}
Hidden 7: Error: Cannot access private property Hidden::$m -> {"\u0000Hidden\u0000m":0}
Hidden "x": Error: Cannot access private property Hidden::$m -> {"\u0000Hidden\u0000m":0}
Hidden "8": Error: Cannot access private property Hidden::$m -> {"\u0000Hidden\u0000m":0}
Hidden null: Error: Cannot access private property Hidden::$m -> {"\u0000Hidden\u0000m":0}
Hidden 1.5: Error: Cannot access private property Hidden::$m -> {"\u0000Hidden\u0000m":0}
Hook 7: 7 -> {"m":14}
Hook "x": "x" -> {"m":"X"}
Hook "8": "8" -> {"m":"8"}
Hook null: null -> {"m":0}
Hook 1.5: 1.5 -> {"m":3}
Magic 7: 7 -> {"seen":["m",7]}
Magic "x": "x" -> {"seen":["m","x"]}
Magic "8": "8" -> {"seen":["m","8"]}
Magic null: null -> {"seen":["m",null]}
Magic 1.5: 1.5 -> {"seen":["m",1.5]}
int(300)
