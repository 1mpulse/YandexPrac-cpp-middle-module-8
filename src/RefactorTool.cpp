#include "clang/ASTMatchers/ASTMatchers.h"
#include "clang/ASTMatchers/ASTMatchFinder.h"
#include "clang/Frontend/FrontendActions.h"
#include "clang/Lex/Lexer.h"
#include "clang/Tooling/CommonOptionsParser.h"
#include "clang/Tooling/Tooling.h"
#include "clang/Tooling/Refactoring.h"
#include "clang/Rewrite/Core/Rewriter.h"
#include "llvm/Support/CommandLine.h"

#include <unordered_set>

#include "RefactorTool.h"

using namespace clang;
using namespace clang::ast_matchers;
using namespace clang::tooling;

static llvm::cl::OptionCategory ToolCategory("refactor-tool options");

// Метод run вызывается для каждого совпадения с матчем. 
// Мы проверяем тип совпадения по bind-именам и применяем рефакторинг.
void RefactorHandler::run(const MatchFinder::MatchResult &Result) {
    auto& Diag = Result.Context->getDiagnostics();
    auto& SM = *Result.SourceManager; // Получаем SourceManager для проверки isInMainFile

    if (const auto *Dtor = Result.Nodes.getNodeAs<CXXDestructorDecl>("nonVirtualDtor")) {
        handle_nv_dtor(Dtor, Diag, SM);
    }

    if (const auto *Method = Result.Nodes.getNodeAs<CXXMethodDecl>("missingOverride")) {
        handle_miss_override(Method, Diag, SM);
    }

    if (const auto *LoopVar = Result.Nodes.getNodeAs<VarDecl>("loopVar")) {
        handle_crange_for(LoopVar, Diag, SM);
    }
}

//todo: необходимо реализовать обработку случая невиртуального деструктора
void RefactorHandler::handle_nv_dtor(const CXXDestructorDecl *Dtor,
                            DiagnosticsEngine &Diag,
                            SourceManager &SM) {

    const auto DtorLocation = Dtor->getLocation();

    if (!SM.isWrittenInMainFile(DtorLocation))
        return;

    const unsigned Location = DtorLocation.getRawEncoding();
    if (!virtualDtorLocations.insert(Location).second)
        return;

    Rewrite.InsertTextBefore(DtorLocation, "virtual ");

    const unsigned DiagID = Diag.getCustomDiagID(
            DiagnosticsEngine::Remark,
            "Объявлен деструктор"
        );
    Diag.Report(Dtor->getLocation(), DiagID);
}

void RefactorHandler::handle_miss_override(const CXXMethodDecl *Method,
                            DiagnosticsEngine &Diag,
                            SourceManager &SM) {
    const auto MethodLocation = Method->getLocation();
    if (!SM.isWrittenInMainFile(MethodLocation))
        return;

    const auto NameEnd = Method->getNameInfo().getEndLoc();
    bool Invalid = false;
    StringRef Code = SM.getBufferData(SM.getFileID(NameEnd), &Invalid);
    if (Invalid)
        return;

    unsigned Start = SM.getFileOffset(NameEnd);
    int Parentheses = 0;
    bool ParametersStarted = false;

    for (unsigned i = Start; i < Code.size(); ++i)
    {
        if (Code[i] == '(')
        {
            ParametersStarted = true;
            ++Parentheses;
        }

        if (Code[i] == ')')
        {
            --Parentheses;
            if (ParametersStarted && !Parentheses)
            {
                SourceLocation RParenLocation = NameEnd.getLocWithOffset(i - Start);
                Rewrite.InsertTextAfterToken(RParenLocation, " override");
                break;
            }
        }
    }

    const unsigned DiagID = Diag.getCustomDiagID(
            DiagnosticsEngine::Remark,
            "Объявлен метод"
        );
    Diag.Report(Method->getLocation(), DiagID);
}

void RefactorHandler::handle_crange_for(const VarDecl *LoopVar,
                                        DiagnosticsEngine &Diag,
                                        SourceManager &SM){
    const auto VarLocation = LoopVar->getLocation();
    if (!SM.isWrittenInMainFile(VarLocation))
        return;

    if (LoopVar->getType()->isFundamentalType())
        return;

    const auto TypeInfo = LoopVar->getTypeSourceInfo();
    if (TypeInfo == nullptr)
        return;

    const auto TypeEnd = TypeInfo->getTypeLoc().getEndLoc();
    auto InsertLocation = Lexer::getLocForEndOfToken(TypeEnd, 0, SM, Rewrite.getLangOpts());
    if (InsertLocation.isInvalid())
        return;

    Rewrite.InsertTextBefore(InsertLocation, "&");

    const unsigned DiagID = Diag.getCustomDiagID(
            DiagnosticsEngine::Remark,
            "Объявлена переменная"
        );
    Diag.Report(LoopVar->getLocation(), DiagID);
}

//todo: ниже необходимо реализовать матчеры для поиска узлов AST
//note: синтаксис написания матчеров точно такой же как и для использования clang-query
/*
    Пример того, как может выглядеть реализация:
    auto AllClassesMatcher()
    {
        return cxxRecordDecl().bind("classDecl");
    }
*/
auto NvDtorMatcher()
{
    return cxxRecordDecl(
        isDefinition(),
        isDerivedFrom(
            cxxRecordDecl(
                has(cxxDestructorDecl(
                    unless(isVirtual()),
                    unless(isImplicit())
                ).bind("nonVirtualDtor"))
            )
        )
    );
}

auto NoOverrideMatcher()
{
    return cxxMethodDecl(
        isOverride(),
        unless(hasAttr(attr::Override)),
        unless(cxxDestructorDecl()),
        unless(isImplicit())
    ).bind("missingOverride");
}

auto NoRefConstVarInRangeLoopMatcher()
{
    return cxxForRangeStmt(
        hasLoopVariable(
            varDecl(
                hasType(isConstQualified()),
                unless(hasType(referenceType())),
                unless(hasType(builtinType()))
            ).bind("loopVar")
        )
    );
}

// Конструктор принимает Rewriter для изменения кода.
ComplexConsumer::ComplexConsumer(Rewriter &Rewrite) : Handler(Rewrite) {
    // Создаем MatchFinder и добавляем матчеры.
    Finder.addMatcher(NvDtorMatcher(), &Handler);
    Finder.addMatcher(NoOverrideMatcher(), &Handler);
    Finder.addMatcher(NoRefConstVarInRangeLoopMatcher(), &Handler);
}

// Метод HandleTranslationUnit вызывается для каждого файла.
void ComplexConsumer::HandleTranslationUnit(ASTContext &Context) {
    Finder.matchAST(Context);
}


std::unique_ptr<ASTConsumer> CodeRefactorAction::CreateASTConsumer(CompilerInstance &CI,
                                                StringRef file) {
    RewriterForCodeRefactor.setSourceMgr(CI.getSourceManager(), CI.getLangOpts());
    return std::make_unique<ComplexConsumer>(
        RewriterForCodeRefactor);
}

bool CodeRefactorAction::BeginSourceFileAction( CompilerInstance &CI) {
// Инициализируем Rewriter для рефакторинга.
RewriterForCodeRefactor.setSourceMgr(CI.getSourceManager(),
                                        CI.getLangOpts());
    return true;  // Возвращаем true, чтобы продолжить обработку файла.
}

void CodeRefactorAction::EndSourceFileAction() {
    // Применяем изменения в файле.
    if (RewriterForCodeRefactor.overwriteChangedFiles()) {
        llvm::errs() << "Error applying changes to files.\n";
    }
}


int main(int argc, const char **argv) {
    // Парсер опций: Обрабатывает флаги командной строки, компиляционные базы данных.
    auto ExpectedParser = CommonOptionsParser::create(argc, argv, ToolCategory);
    if (!ExpectedParser) {
        llvm::errs() << ExpectedParser.takeError();
        return 1;
    }
    CommonOptionsParser &OptionsParser = ExpectedParser.get();
    // Создаем ClangTool
    ClangTool Tool(OptionsParser.getCompilations(), OptionsParser.getSourcePathList());
    // Запускаем RefactorAction.
    return Tool.run(newFrontendActionFactory<CodeRefactorAction>().get());
}
