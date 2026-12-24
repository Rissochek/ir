#include <gtest/gtest.h>

#include <string>
#include <utility>
#include <vector>

#include "ir/text/stemmer.hpp"

namespace {

std::string stem(const std::string& word) {
    ir::RussianStemmer stemmer;
    const ir::StringView result = stemmer.stem(ir::StringView(word.data(), word.size()));
    return std::string(result.data(), result.size());
}

class RussianStemmerTest : public ::testing::TestWithParam<std::pair<std::string, std::string>> {};

}


TEST(RussianStemmer, NounFormsCollapse) {
    EXPECT_EQ(stem("звезда"), "звезд");
    EXPECT_EQ(stem("звезды"), "звезд");
    EXPECT_EQ(stem("звезде"), "звезд");
    EXPECT_EQ(stem("звездой"), "звезд");
    EXPECT_EQ(stem("галактики"), "галактик");
    EXPECT_EQ(stem("планетами"), "планет");
    EXPECT_EQ(stem("телескопами"), "телескоп");
    EXPECT_EQ(stem("спутниками"), "спутник");
}


TEST(RussianStemmer, AdjectiveAndParticipleForms) {
    EXPECT_EQ(stem("космический"), "космическ");
    EXPECT_EQ(stem("космического"), "космическ");
    EXPECT_EQ(stem("наблюдения"), "наблюден");
    EXPECT_EQ(stem("наблюдением"), "наблюден");
    EXPECT_EQ(stem("великая"), "велик");
    EXPECT_EQ(stem("красивое"), "красив");
}


TEST(RussianStemmer, VerbFormsCollapse) {
    EXPECT_EQ(stem("изучаются"), "изуча");
    EXPECT_EQ(stem("думают"), "дума");
    EXPECT_EQ(stem("думающую"), "дума");
    EXPECT_EQ(stem("рассказывали"), "рассказыва");
}


TEST(RussianStemmer, SuperlativeDegree) {
    EXPECT_EQ(stem("сильнейший"), "сильн");
    EXPECT_EQ(stem("сильнейшего"), "сильн");
    EXPECT_EQ(stem("смелейший"), "смел");
    EXPECT_EQ(stem("новейшие"), "нов");
}


TEST(RussianStemmer, GerundAndReflexive) {
    EXPECT_EQ(stem("сделав"), "сдела");
    EXPECT_EQ(stem("сделавшись"), "сдела");
    EXPECT_EQ(stem("учившись"), "уч");
    EXPECT_EQ(stem("учась"), "уч");
}


TEST(RussianStemmer, FoldsYoToYe) {
    EXPECT_EQ(stem("чёрная"), stem("черная"));
    EXPECT_EQ(stem("чёрная"), "черн");
}


TEST(RussianStemmer, KeepsShortWordsIntact) {
    EXPECT_EQ(stem("би"), "би");
    EXPECT_EQ(stem("ти"), "ти");
    EXPECT_EQ(stem("йод"), "йод");
    EXPECT_EQ(stem("шла"), "шла");
}

TEST(RussianStemmer, HandlesEmptyAndLatin) {
    EXPECT_EQ(stem(""), "");
    EXPECT_EQ(stem("telescope"), "telescope");


    EXPECT_EQ(stem("NASA"), "NASA");
}


TEST(RussianStemmer, ConvergesAfterTwoPasses) {
    const std::vector<std::string> words = {"звезда", "космического", "наблюдениями",
                                            "сильнейшего", "сделавшись"};
    for (const std::string& word : words) {
        const std::string twice = stem(stem(word));
        EXPECT_EQ(stem(twice), twice) << "основа не стабилизировалась: " << word;
    }
}

TEST(RussianStemmer, RespectsOutputCapacity) {
    ir::RussianStemmer stemmer;
    char buffer[6] = {};
    const std::size_t length =
        stemmer.stem(ir::StringView("космического"), buffer, sizeof(buffer));
    EXPECT_LE(length, sizeof(buffer));
    EXPECT_EQ(std::string(buffer, length), "кос");
}

TEST(RussianStemmer, TableMatchesReferenceImplementation) {


    const std::vector<std::pair<std::string, std::string>> cases = {
        {"астрономия", "астроном"},   {"астрономии", "астроном"},
        {"астрофизика", "астрофизик"}, {"астрофизикой", "астрофизик"},
        {"планетами", "планет"},      {"галактики", "галактик"},
        {"наблюдением", "наблюден"},  {"спутников", "спутник"},
        {"космос", "космос"},         {"черные", "черн"},
        {"дыры", "дыр"},              {"изучаются", "изуча"},
        {"великий", "велик"},         {"страннейший", "стран"},
        {"зданий", "здан"},           {"линий", "лин"},
        {"идти", "идт"},              {"шёл", "шел"},
        {"рассказала", "рассказа"},   {"прочитав", "прочита"},
        {"весенний", "весен"},        {"осенний", "осен"},
        {"тишайший", "тишайш"},       {"высочайший", "высочайш"},
    };
    for (const auto& [word, expected] : cases) {
        EXPECT_EQ(stem(word), expected) << "слово: " << word;
    }
}
