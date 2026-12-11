# Evaluated once at startup. Anything declared here is callable from C++ via rakupp::call.

my $calls = 0;

sub greet($name) {
    $calls++;

    my $who = $name.trim || 'stranger';

    %(
        message  => "Hello, $who! Greetings from Raku.",
        reversed => $who.flip,
        letters  => $who.comb(/\w/).elems,
        primes   => (1..*).grep(*.is-prime).head($who.chars max 1).List,
        calls    => $calls,
        time     => DateTime.now.hh-mm-ss,
    )
}
