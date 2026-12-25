// Genre families: a few tiles for the search page, made from the thousands of genre names found in files.
//
// A genre name is read word by word, and its last known word decides: "folk metal" is metal, "jazz rap" is rap,
// "ambient techno" is techno. Phrases that mean something other than their words are looked up first ("new wave",
// "country rock"), then single words, then endings such as -core, -step and -pop. Words that only colour a name
// ("indie", "acoustic") count when nothing else is known.
// "/", "," and ";" separate several names. A name with nothing known in it has no family: its music appears everywhere
// except behind these tiles.
#include "library_data.h"

// The numbers never change: apps use them to translate the names.
const char *const so_family_name[SO_FAMILIES + 1] = { "", "Jazz", "Electronic", "Classical", "Soul and hip-hop", "Ambient", "Folk and songs", "Loud", "Latin",
    "Rock", "Pop", "Blues and country", "Reggae", "Around the world", "Soundtracks" };
enum { JAZZ = 1, ELECTRONIC, CLASSICAL, SOUL, AMBIENT, FOLK, LOUD, LATIN, ROCK, POP, BLUES, REGGAE, WORLD, SCREEN };

// All words are written as so_text_fold returns them, with a space on both sides.
static const char *const words[SO_FAMILIES + 1] = { "",
    " jazz bop bebop dixieland swing ragtime stride vocalese jazzy jive ジャズ じゃず джаз ",
    " electronic electronica electronique elektronik elektronisch elettronica electronics techno house trance electro edm rave gabber gabba hardstyle jungle "
        "dubstep breaks"
    " breakbeat breakbeats downtempo idm glitch psytrance goa eurodance dnb bass garage club ebm bigbeat tekno freetekno schranz chiptune chillout glitchhop"
    " footwork juke moombahton balearic acousmatic electroacoustic synth amapiano hardgroove donk hardbass jumpstyle makina bleep psy illbient leftfield disko"
    " eurobeat nrg electroclash aggrotech wonky dubstyle rawstyle bassline hardtekk outrun gqom neurofunk drumfunk microfunk darkwave nustyle hardtek "
        "hardtechno riddimstep complextro microsound plunderphonics vinahouse phonk えれくとろにっく てくの электроника техно ",
    " classical classique classica clasica klassik klassisk klassiek klasik baroque barock opera operas operetta choral symphony symphonies concerto concertos "
        "sonata sonatas"
    " cantata oratorio requiem motet madrigal serialism gregorian plainchant plainsong lied lieder ballet zarzuela fugue toccata suite nocturne etude prelude"
    " quartet cello violin piano organ harpsichord neoclassical neoclassicism spectralism totalism verismo chorale polyphony mass overture impromptu mazurka "
        "waltz polonaise singspiel fantasia bagatelle capriccio canzona divertissement serenade くらしっく классика классическая ",
    " soul funk rnb rap hop hiphop trap drill grime motown disco gospel doowop crunk hyphy plugg gangsta neosoul rapcore turntablism"
    " boogie urban bounce snap jerk ひっぷほっぷ рэп рап хип ",
    " ambient drone drones meditation soundscape soundscapes lowercase healing relaxation psybient chill sleep binaural あんびえんと эмбиент ",
    " folk americana songwriter songwriters chanson fado celtic irish scottish shanty shanties skiffle cantautor cantautori cantautore liedermacher volksmusik "
        "troubadour"
    " volkstumlich folklore folclore cancion filk шансон бард фолк ",
    " metal harte punk hardcore emo thrash doom sludge grind grindcore screamo djent powerviolence"
    " crust oi noise deathgrind melodeath neocrust nwobhm skramz めたる "
        "ぱんく метал металл панк ",
    " latin latino latina salsa bachata merengue cumbia reggaeton regueton tango bolero bossa samba mpb mambo cha mariachi ranchera ranchero norteno tejano "
        "banda corrido corridos"
    " vallenato forro sertanejo pagode axe tropicalia choro timba guaracha guajira boogaloo huayno milonga candombe charanga danzon pachanga frevo maracatu "
        "mexicana mexicano"
    " duranguense brega tecnobrega dembow trova chicha grupero rumba son guaguanco bossanova cueca chamame carioca narcocorrido sierreno pasillo bomba plena "
        "huapango lambada chachacha habanera zamba murga cuarteto champeta bambuco porro marinera festejo joropo conjunto baiao xote piseiro perreo neoperreo ",
    " rock glam madchester grunge shoegaze psychedelia psychobilly rockabilly aor prog goth merseybeat freakbeat surf stoner zeuhl kei ろっく рок ",
    " pop schlager levenslied christian jpop kpop cpop enka kayo kayokyoku trot chart hits oldies lounge exotica idol variete varietes ぽっぷ ぽっぷす поп эстрада ",
    " blues country bluegrass tonk outlaw nashville bakersfield zydeco cajun western hillbilly yodeling bluesy honky countrypolitan блюз кантри ",
    " reggae ska dancehall dub rocksteady ragga riddim bluebeat mento nyahbinghi steppers れげえ регги ",
    " world entekhno africa african afrobeat afrobeats afro highlife soukous juju mbalax rai qawwali"
    " raga hindustani carnatic gamelan klezmer flamenco balkan gypsy "
        "romani polka"
    " calypso soca zouk kompa compas gnawa chaabi shaabi arabic arab persian turkish bhangra bollywood bhajan ghazal kirtan taiko ethnic gagaku hawaiian "
        "kuduro kizomba kwaito"
    " mbaqanga mugham dangdut laiko rebetiko rebetika chalga manele morna funana coladeira chimurenga palmwine sufi filmi mizrahi chant celtique worldbeat "
        "maloya sega"
    " tarab arabesque kroncong keroncong luk mor tuvan inuit aboriginal morris gugak pansori bikutsi makossa fuji apala mande griot taarab semba wassoulou "
        "benga kwela salegy isicathamiya maskanda arabesk dabke mbube marrabenta minyo batucada chutney biguine beguine ",
    " soundtrack soundtracks ost score scores film films movie movies cinema broadway theatre theater tunes game games vgm anime tv television stage screen "
        "musical musicals filmmusik bso"
    " trailer さうんどとらっく あにめ саундтрек " };
static const char *const weak[SO_FAMILIES + 1] = { "",
    " fusion improvisation ", " dance dancefloor industrial minimal acid experimental beats ",
    (" orchestral orchestra chamber choir symphonic renaissance medieval romantic minimalism modernism impressionism romanticism "), "", "",
    " acoustic traditional song songs ballad singer ", " heavy ", " tropical ",
        " indie alternative alternativo alternatif progressive psychedelic gothic british mod ",
    " teen vocal vocals beat ", " roots delta ", "", " asian indian chinese japanese korean thai eastern caribbean ", " cinematic " };
static const char *const phrases[SO_FAMILIES + 1] = { "",
    "third stream,big band,jazz funk,boogie woogie,m base,soul jazz,cool school",
    "electro swing,uk hardcore,happy hardcore,digital hardcore,breakbeat hardcore,hardcore techno,hardcore breaks,industrial hardcore,early hardcore,"
        "mainstream hardcore,j core,uk garage,speed garage,future garage"
    ",drum and bass,liquid funk,broken beat,hard renaissance,hands up,drum n bass,d and b,trip hop,big beat,italo disco,nu disco,space disco,euro disco,italo "
        "dance,electro disco,electro funk,acid breaks,new beat,8 bit,16 bit,hi nrg,uk funky,ghetto funk"
    ",future funk,jump up,power noise,harsh ebm,musique concrete,trap edm,edm trap,hybrid trap,vapor trap,future riddim,baltimore club,power electronics,drill "
        "and bass,ballroom house,french touch,chill out,acid lounge,synth punk,electro punk,cosmic disco,industrial dance",
    "string quartet,early music,art song,gregorian chant,byzantine chant,ambrosian chant,avant garde classical,contemporary classical,modern classical,neo "
        "classical,brass band,string ensemble,art songs,musica clasica,musique classique,20th century,21st century",
    "r and b,dirty south,chopped and screwed,rhythm and blues,hip hop,new jack swing,quiet storm,go go,doo wop,boom bap,p funk,g funk,soul blues,philly soul,"
        "miami bass,spirituals",
    "new age,space music,field recording,field recordings,nature sounds,dark ambient,white noise,deep listening,berlin school,ambient music",
    "singer songwriter,american primitive guitar,irish folk,sea shanty,anti folk,volkstumliche musik,cantiga de amigo,protest song,cancao,canzone d autore,"
        "canzone napoletana",
    "d beat,punk rock,post hardcore,riot grrrl,hard core,harsh noise,nu metal,death n roll,wall of noise,black n roll",
    "latin pop,latin urban,latin rock,latin soul,latin alternative,rock en espanol,bossa nova,nueva cancion,nova cancao,cha cha cha,latin hip hop,latin rap,"
        "funk brasileiro,baile funk,funk carioca,trap latino,latin trap,nueva trova,musica popular brasileira"
    ",samba rock,latin ballad,regional mexicano,nuevo tango,son cubano,son jarocho,son huasteco,vals criollo,vals peruano,urbano latino,banda sinaloense,"
        "corridos tumbados,latin disco",
    "new wave,rock opera,no wave,cold wave,post punk,rock and roll,rock n roll,jam band,jam bands,jangle pop,noise pop,british invasion,paisley underground,"
        "canterbury scene,dance punk,art punk,brit pop,country rock,garage punk,neue deutsche welle,proto punk,visual kei,british rhythm and blues,dark wave,"
        "british blues rock,classic rock,noise rock,mod revival",
    "easy listening,new romantic,tin pan alley,adult contemporary,city pop,boy band,girl group,girl groups,ye ye,a cappella,acappella,traditional pop,brill "
        "building,sunshine pop,top 40,j pop,k pop,c pop,dance pop,power pop,europop,italo pop,beat music,liscio,barbershop,nederpop,close harmony,wall of "
        "sound,standards,variete francaise,j r and b,teen idol",
    "old time,jug band,honky tonk,western swing,country gospel,country blues,country soul,country pop,piano blues,country folk,jump blues,piedmont,cowboy,blue "
        "yodel,country rap,country hip hop",
    "lovers rock,two tone,2 tone,roots reggae,dub poetry,reggae fusion,reggae pop,reggae rock,ska jazz,reggae gospel,ska revival",
    "world fusion,indian classical,hindustani classical,carnatic classical,persian classical,iranian classical,turkish classical,ottoman classical,arabic "
        "classical,arab classical,chinese classical,korean classical,japanese classical"
    ",andalusian classical,andalusi classical,vietnamese classical,thai classical,malay classical,indonesian classical,burmese classical,lao classical,"
        "cambodian classical,azerbaijani classical,turkish folk,indian folk,congolese rumba,catalan rumba,rumba congolaise,flamenco pop,afro pop,desert blues,"
        "tuareg blues,african blues,throat singing"
    ",middle eastern,steel band,steelpan,cape verdean,beijing opera,peking opera,cantonese opera,chinese opera,kunqu,turbo folk,tishoumaren,arabic pop,arabic "
        "jazz,balkan brass band,pacific islands,shona mbira,hindustani,buddhist chant,qur anic recitation,vedic chant,pungmul,afro funk,native american,andean "
        "music,andean",
    "video game,video game music,video games,library music,production music,show tunes,bande originale,banda sonora,trilha sonora,colonna sonora,bande "
        "originale de film,musique de film,incidental music,original score,film score,background music,tv music,theme music,rock musical" };
static const struct { const char *end; u8 family; } endings[] = {
    { "acidcore", ELECTRONIC }, { "breakcore", ELECTRONIC }, { "speedcore", ELECTRONIC }, { "terrorcore", ELECTRONIC }, { "frenchcore", ELECTRONIC },
        { "nightcore", ELECTRONIC }, { "trancecore", ELECTRONIC },
    { "raggacore", ELECTRONIC }, { "splittercore", ELECTRONIC }, { "lolicore", ELECTRONIC }, { "mashcore", ELECTRONIC }, { "drumcore", ELECTRONIC },
        { "dubcore", ELECTRONIC }, { "darkcore", ELECTRONIC }, { "flashcore", ELECTRONIC },
    { "horrorcore", SOUL }, { "nerdcore", SOUL }, { "slowcore", ROCK }, { "sadcore", ROCK }, { "britpop", ROCK }, { "afropop", WORLD }, { "tropipop", LATIN },
        { "ethnopop", WORLD }, { "synthpop", POP },
    { "noisecore", LOUD }, { "core", LOUD }, { "grind", LOUD }, { "punk", LOUD }, { "metal", LOUD }, { "violence", LOUD },
    { "step", ELECTRONIC }, { "wave", ELECTRONIC }, { "tronica", ELECTRONIC }, { "tronic", ELECTRONIC }, { "trance", ELECTRONIC }, { "techno", ELECTRONIC },
        { "house", ELECTRONIC }, { "synth", ELECTRONIC },
    { "folk", FOLK }, { "jazz", JAZZ }, { "bop", JAZZ }, { "pop", POP }, { "rock", ROCK }, { "gaze", ROCK }, { "billy", ROCK }, { "funk", SOUL },
        { "soul", SOUL }, { "rap", SOUL }, { "hop", SOUL }, { "trap", SOUL },
    { "blues", BLUES }, { "ambient", AMBIENT }, { "cumbia", LATIN }, { "merengue", LATIN }, { "samba", LATIN }, { "salsa", LATIN }, { "musik", 0 } };

static u32 word_family(const char *const table[], const char *at, u32 size) {
    for (u32 f = 1; f <= SO_FAMILIES; f++) for (const char *p = table[f]; *p;) {
        u32 n = (u32)strcspn(p, " ");
        if (n && n == size && !memcmp(p, at, n)) return f;
        p += n + (p[n] == ' ');
    }
    return 0;
}
static u32 ending_family(const char *at, u32 size) {
    for (u32 i = 0; i < SO_LEN(endings); i++) {
        u32 n = (u32)strlen(endings[i].end);
        if (size > n - (n > 5) && size >= n && !memcmp(at + size - n, endings[i].end, n)) return endings[i].family;
    }
    return 0;
}
static u32 phrase_family(const char *at, u32 left, u32 *size) { // the longest phrase that begins here
    u32 best = 0, most = 0;
    for (u32 f = 1; f <= SO_FAMILIES; f++) for (const char *p = phrases[f]; *p;) {
        u32 n = (u32)strcspn(p, ",");
        if (n > most && n <= left && !memcmp(p, at, n) && (n == left || at[n] == ' ')) { best = f; most = n; }
        p += n + (p[n] == ',');
    }
    *size = most;
    return best;
}
// The families of one name, or of two joined by "and", in the form that so_genre_families returns.
static u32 families_of(so_str name_) {
    char room[SO_FOLD_ROOM(200)];
    u32 n = so_text_fold((so_str){ name_.at, SO_MIN(name_.size, 200u) }, room, sizeof room, NULL), strong = 0, light = 0, all = 0;
#define ALSO(f) (all |= 1u << ((f) - 1) | (all ? 0 : 1u << ((f) + 15)))
    for (u32 i = 0; i < n;) {
        u32 size, f = phrase_family(room + i, n - i, &size);
        if (!f) {
            size = 0;
            while (i + size < n && room[i + size] != ' ') size++;
            if (!(f = word_family(words, room + i, size)) && !(f = ending_family(room + i, size)) && (f = word_family(weak, room + i, size))) {
                light = f;
                f = 0;
            }
        }
        if (f) strong = f;
        else if (strong && size == 3 && !memcmp(room + i, "and", 3)) { ALSO(strong); strong = 0; }
        i += size + 1;
    }
    if (strong) ALSO(strong); else if (light && !all) ALSO(light);
    return all;
}

u32 so_genre_families(so_str genres_) {
    u32 all = 0;
    for (u32 i = 0; i < genres_.size;) {
        u32 end = i;
        while (end < genres_.size && !strchr("\x1f;/,|", genres_.at[end])) end++;
        u32 f = families_of((so_str){ genres_.at + i, end - i });
        all |= all ? f & 0xffff : f;
        i = end + 1;
    }
    return all;
}
