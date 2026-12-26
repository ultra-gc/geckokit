// Helpers for reading an ini file: key = value per line, in any case, # for a comment. Needs fat.c's lower().

// Whether text up to end is word, ignoring case
static bool same_word(const char* text, const char* const end, const char* word)
{
    for (; text < end && *word; ++text, ++word)
    {
        if (lower(*text) != *word)
        {
            return 0;
        }
    }
    return text == end && !*word;
}

// Moves from and end past the spaces, tabs and returns around the text between them
static void trim(const char** const from, const char** const end)
{
    while (*from < *end && (**from == ' ' || **from == '\t'))
    {
        ++*from;
    }
    while (*end > *from && ((*end)[-1] == ' ' || (*end)[-1] == '\t' || (*end)[-1] == '\r'))
    {
        --*end;
    }
}
