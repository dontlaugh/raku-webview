# Every sub in app/*.raku is callable from the page as `await raku.<name>(...)`.
# Prefix a name with an underscore to keep it private. Kebab-case subs are
# reachable in camelCase: `sub word-count` is `raku.wordCount(...)`.

my $calls = 0;

sub greet($name) {
    $calls++;

    my $who = _clean($name);

    %(
        message  => "Hello, $who! Greetings from Raku.",
        reversed => $who.flip,
        letters  => $who.comb(/\w/).elems,
        primes   => (1..*).grep(*.is-prime).head($who.chars max 1).List,
        calls    => $calls,
        time     => DateTime.now.hh-mm-ss,
    )
}

sub add($a, $b) { $a + $b }

sub word-count($text) { $text.words.elems }

sub _clean($name) { $name.trim || 'stranger' }
