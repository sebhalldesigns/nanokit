/***************************************************************
**
** Nanokit Source File
**
** File         :  ua_css.c
** Module       :  style
** Author       :  SH
** Created      :  2026-12-06 (YYYY-MM-DD)
** License      :  MIT
** Description  :  User-agent stylesheet (element defaults), parsed before
**                 author CSS and treated as a lower origin.
**
***************************************************************/

/***************************************************************
** MARK: INCLUDES
***************************************************************/

#include <style/style.h>

/***************************************************************
** MARK: CONSTANTS & MACROS
***************************************************************/

/***************************************************************
** MARK: TYPEDEFS
***************************************************************/

/***************************************************************
** MARK: STATIC VARIABLES
***************************************************************/

/***************************************************************
** MARK: STATIC FUNCTION DEFS
***************************************************************/

/***************************************************************
** MARK: PUBLIC FUNCTIONS
***************************************************************/

const char *const nk_ua_css =
    "div,p{display:block} p{margin-top:1em;margin-bottom:1em} span{} "
    "button{display:flex;align-items:center;justify-content:center;padding:1px 6px;"
    "border:1px solid #767676;border-radius:3px;background-color:#efefef;color:#000} "
    "button:hover{background-color:#e5e5e5;border-color:#4f4f4f} "
    "button:active{background-color:#d0d0d0} "
    "input,textarea{display:block;border:1px solid #767676;border-radius:2px;"
    "background-color:#fff;color:#000} "
    "input{padding:1px 2px} textarea{padding:2px} "
    "style{display:none}";
